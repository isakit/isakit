//===- PartialEvaluator.cpp - Specialization to static IR -----------------===//
//
// The partial evaluator walks the dynamic IR of a root with values that are
// static, dynamic, or partially static, and builds the residual function as
// it goes. Static operations are evaluated by the interpreter. A path holds
// the frames of the unfolded calls, the current values of the globals it
// touched, and the residual block it appends to. At a dynamic branch the path
// is copied, each copy runs to the immediate postdominator of the branch or to
// the point where the paths that continue its loop join, and the copies that
// reach the same point are merged with block arguments.
//
//===----------------------------------------------------------------------===//

#include "isakit/Specialize/PartialEvaluator.h"
#include "Specializer.h"

#include "isakit/Dialect/Var/Var.h"

#include "mlir/Dialect/ControlFlow/IR/ControlFlowOps.h"
#include "mlir/Dialect/UB/IR/UBOps.h"
#include "mlir/IR/Verifier.h"
#include "mlir/Interfaces/ControlFlowInterfaces.h"
#include "mlir/Interfaces/SideEffectInterfaces.h"
#include "mlir/Pass/PassManager.h"
#include "mlir/Transforms/Passes.h"
#include "llvm/ADT/TypeSwitch.h"
#include "llvm/Support/thread.h"

using namespace isakit::spec;
using namespace isakit::spec::detail;
namespace var = isakit::var;

bool Specializer::fail(Location loc, const Twine &message) {
  if (!failed) {
    loc->walk([&](Location l) {
      if (auto file = dyn_cast<FileLineColLoc>(l)) {
        err << file.getFilename().getValue() << ":" << file.getLine() << ":"
            << file.getColumn() << ": ";
        return WalkResult::interrupt();
      }
      return WalkResult::advance();
    });
    err << "specialization error: " << message << "\n";
    if (active)
      for (auto &frame : llvm::reverse(active->frames))
        err << "  in " << frame->func.getSymName() << "\n";
    for (const InputInfo &info : inputs)
      if (info.parameter && info.rangeNeeded)
        err << "  " << describeInput(info)
            << " has no range, which the configuration can give\n";
  }
  failed = true;
  return false;
}

//===----------------------------------------------------------------------===//
// Paths
//===----------------------------------------------------------------------===//

Frame &Specializer::top(Path &p) {
  std::shared_ptr<Frame> &frame = p.frames.back();
  if (frame.use_count() > 1)
    frame = std::make_shared<Frame>(*frame);
  return *frame;
}

PValue Specializer::get(Path &p, Value v) {
  auto &values = p.frames.back()->values;
  auto it = values.find(v);
  if (it == values.end()) {
    fail(v.getLoc(), "value used before it is defined");
    return PValue::of(RuntimeValue());
  }
  return it->second;
}

void Specializer::set(Path &p, Value v, PValue value) {
  top(p).values[v] = std::move(value);
}

void Specializer::enter(Path &p, Block *block, ArrayRef<PValue> args) {
  Frame &frame = top(p);
  for (auto [arg, value] : llvm::zip(block->getArguments(), args))
    frame.values[arg] = value;
  frame.ip = block->begin();
}

SmallVector<PValue> Specializer::values(Path &p, ValueRange range) {
  SmallVector<PValue> result;
  for (Value v : range)
    result.push_back(get(p, v));
  return result;
}

void Specializer::exitWith(Path &p, std::string outcome) {
  exits.push_back(Exit{p, std::move(outcome), {}, std::nullopt, {}});
}

/// Returns the immediate postdominator of a block, or null when it has none.
Block *Specializer::postDominator(func::FuncOp func, Block *block) {
  if (func.getBody().hasOneBlock())
    return nullptr;
  std::unique_ptr<PostDominanceInfo> &info = postDominance[func];
  if (!info)
    info = std::make_unique<PostDominanceInfo>(func);
  auto *node = info->getNode(block);
  if (!node || !node->getIDom())
    return nullptr;
  return node->getIDom()->getBlock();
}

/// Runs a path until it reaches the operation `stop` in the frame at `depth`
/// or leaves that frame, and returns the paths that did, merged where they
/// meet. Paths that end the root are recorded as exits.
SmallVector<Path> Specializer::runPath(Path p, Operation *stop, size_t depth) {
  SmallVector<Path> done;
  while (!failed) {
    if (p.frames.size() < depth) {
      done.push_back(std::move(p));
      return done;
    }
    Frame &frame = *p.frames.back();
    if (p.frames.size() == depth && stop && &*frame.ip == stop) {
      done.push_back(std::move(p));
      return done;
    }
    if (++steps > options.maxSteps) {
      fail(frame.ip->getLoc(), "the operation budget is exhausted");
      return {};
    }
    Operation &op = *frame.ip;
    auto branch = dyn_cast<cf::CondBranchOp>(&op);
    if (branch) {
      PValue c = get(p, branch.getCondition());
      // The failures of a branch report the frames of its path.
      auto failHere = [&](const Twine &message) {
        const Path *outer = active;
        active = &p;
        fail(op.getLoc(), message);
        active = outer;
      };
      if (c.fixed) {
        failHere("branch on an ARBITRARY integer without a range");
        return {};
      }
      recordLoopTest(p, branch, c.isStatic());
      if (c.isStatic()) {
        if (c.value.isUnspecified()) {
          failHere("branch on an unspecified value");
          return {};
        }
        if (c.value.getBool())
          enter(p, branch.getTrueDest(),
                values(p, branch.getTrueDestOperands()));
        else
          enter(p, branch.getFalseDest(),
                values(p, branch.getFalseDestOperands()));
        continue;
      }
      std::pair<size_t, Operation *> key{p.frames.size(), &op};
      // A loop that keeps a dynamic condition is split on an integer of few
      // values that the condition depends on, so that the copies can decide
      // the condition. A loop whose own test is static most likely ends without
      // a split, which is left until the nesting limit.
      CFGLoop *loop = loopOf(op.getBlock());
      bool counted = loop && top(p).countedLoops.contains(loop->getHeader());
      if (llvm::count(activeBranches, key) == (counted ? kMaxLoopNesting : 8) &&
          !llvm::is_contained(p.loopSplits, key))
        if (std::optional<PValue> v =
                loopKey(p, branch.getCondition(), op.getBlock())) {
          p.loopSplits.push_back(key);
          splitRequest = {*v, *rangeOf(*v)};
          for (Path &q : split(std::move(p), op, stop, depth))
            done.push_back(std::move(q));
          return done;
        }
      if (llvm::count(activeBranches, key) > kMaxLoopNesting) {
        fail(op.getLoc(), "loop with a dynamic condition");
        return {};
      }
      Value condition =
          materialize(p, c, branch.getCondition().getType(), {}, op.getLoc());
      if (!condition)
        return {};
      // Without a postdominator, the copies meet where they leave the frame,
      // or at the point this path stops at in the same frame.
      Block *postDomBlock = postDominator(frame.func, op.getBlock());
      Operation *postDom = postDomBlock ? &postDomBlock->front() : nullptr;
      Block *join = postDom ? nullptr : iterationJoin(op.getBlock());
      if (join)
        postDom = &join->front();
      else if (!postDom && p.frames.size() == depth)
        postDom = stop;
      Block *trueBlock = new Block(), *falseBlock = new Block();
      function.getBody().push_back(trueBlock);
      function.getBody().push_back(falseBlock);
      OpBuilder b = at(p);
      cf::CondBranchOp::create(b, op.getLoc(), condition, trueBlock,
                               falseBlock);
      Path pt = p, pf = p;
      pt.insert = trueBlock;
      pt.facts.push_back({condition, true});
      refine(pt, branch.getCondition(), true);
      enter(pt, branch.getTrueDest(), values(pt, branch.getTrueDestOperands()));
      pf.insert = falseBlock;
      pf.facts.push_back({condition, false});
      refine(pf, branch.getCondition(), false);
      enter(pf, branch.getFalseDest(),
            values(pf, branch.getFalseDestOperands()));
      activeBranches.push_back(key);
      SmallVector<Path> arrived = runPath(pt, postDom, p.frames.size());
      for (Path &q : runPath(pf, postDom, p.frames.size()))
        arrived.push_back(std::move(q));
      // The branch stays active during the later iterations of the loop, so
      // that they nest within it.
      if (join && !failed)
        arrived = continueMerged(std::move(arrived),
                                 p.frames.size() == depth ? stop : nullptr,
                                 p.frames.size());
      activeBranches.pop_back();
      if (failed)
        return {};
      // A path that leaves the outermost nesting of a loop may split the
      // next run of the loop again.
      if (!llvm::is_contained(activeBranches, key))
        for (Path &q : arrived)
          llvm::erase(q.loopSplits, key);
      return continueMerged(std::move(arrived), stop, depth);
    }
    ++top(p).ip;
    const Path *outer = active;
    active = &p;
    Step result = step(p, op);
    active = outer;
    if (result == Step::Split) {
      top(p).ip = Block::iterator(&op);
      for (Path &q : split(std::move(p), op, stop, depth))
        done.push_back(std::move(q));
      return done;
    }
    if (result != Step::Continue)
      return done;
  }
  return {};
}

/// Returns the innermost loop of a block, or null.
CFGLoop *Specializer::loopOf(Block *block) {
  Region *region = block->getParent();
  if (region->hasOneBlock())
    return nullptr;
  Loops &l = loops[region];
  if (!l.info) {
    l.dominance = std::make_unique<DominanceInfo>(region->getParentOp());
    l.info = std::make_unique<CFGLoopInfo>(l.dominance->getDomTree(region));
  }
  return l.info->getLoopFor(block);
}

/// Returns whether a block lies in the innermost loop of another block of
/// the same function.
bool Specializer::inLoopOf(Block *block, Block *of) {
  CFGLoop *loop = loopOf(of);
  return loop && loop->contains(block);
}

/// Records whether the test of a loop, the branch that leaves the loop from its
/// header or from a block that branches back to the header, is static. A
/// constant condition never ends the loop and is not a test.
void Specializer::recordLoopTest(Path &p, cf::CondBranchOp branch,
                                 bool isStatic) {
  Block *block = branch->getBlock();
  CFGLoop *loop = loopOf(block);
  if (!loop)
    return;
  Block *header = loop->getHeader();
  if ((block != header &&
       !llvm::is_contained(block->getSuccessors(), header)) ||
      llvm::all_of(block->getSuccessors(),
                   [&](Block *next) { return loop->contains(next); }))
    return;
  bool counted =
      isStatic && !branch.getCondition().getDefiningOp<arith::ConstantOp>();
  if (p.frames.back()->countedLoops.contains(header) == counted)
    return;
  if (counted)
    top(p).countedLoops.insert(header);
  else
    top(p).countedLoops.erase(header);
}

/// Returns the nearest block that every path from a block in a loop reaches
/// before the next iteration, unless the path ends the frame or leaves all
/// loops, or null. The copies of a branch that has no postdominator, because a
/// path from it returns or ends with an error, meet at this block.
Block *Specializer::iterationJoin(Block *block) {
  CFGLoop *innermost = loopOf(block);
  if (!innermost)
    return nullptr;
  auto [it, inserted] = iterationJoins.try_emplace(block, nullptr);
  if (!inserted)
    return it->second;
  // The blocks of the loops that the block reaches, nearest first.
  CFGLoop *outermost = innermost->getOutermostLoop();
  llvm::SetVector<Block *> reached;
  auto visit = [&](Block *from) {
    for (Block *next : from->getSuccessors())
      if (outermost->contains(next))
        reached.insert(next);
  };
  visit(block);
  for (size_t i = 0; i < reached.size(); ++i)
    visit(reached[i]);
  DenseSet<Block *> headers;
  for (CFGLoop *l = innermost; l; l = l->getParentLoop())
    headers.insert(l->getHeader());
  // Returns whether a path reaches the next iteration without the join.
  auto avoids = [&](Block *join) {
    SmallVector<Block *> work{block};
    DenseSet<Block *> seen;
    while (!work.empty())
      for (Block *next : work.pop_back_val()->getSuccessors()) {
        if (next == join || !outermost->contains(next))
          continue;
        if (headers.contains(next))
          return true;
        if (seen.insert(next).second)
          work.push_back(next);
      }
    return false;
  };
  for (CFGLoop *loop = innermost; loop; loop = loop->getParentLoop()) {
    for (Block *join : reached)
      if (loop->contains(join) && !avoids(join))
        return iterationJoins[block] = join;
    headers.erase(loop->getHeader());
  }
  return nullptr;
}

/// Returns whether a block of the dynamic IR can reach itself.
bool Specializer::onCycle(Block *block) {
  auto [it, inserted] = cycles.try_emplace(block, false);
  if (!inserted)
    return it->second;
  SmallVector<Block *> work(block->getSuccessors());
  DenseSet<Block *> seen;
  bool found = false;
  while (!work.empty() && !found) {
    Block *b = work.pop_back_val();
    if (b == block)
      found = true;
    else if (seen.insert(b).second)
      llvm::append_range(work, b->getSuccessors());
  }
  cycles[block] = found;
  return found;
}

void Specializer::refine(Path &p, Value condition, bool taken) {
  Operation *def = condition.getDefiningOp();
  if (!def) {
    // A block argument holds a condition that an operation of the same
    // function computed, which refines the operands of that operation while
    // the frame holds the same residual value for it. The operation must lie
    // on no cycle, since a loop may define its operands again after it.
    auto &values = p.frames.back()->values;
    auto it = values.find(condition);
    if (it == values.end() || it->second.kind != PValue::Kind::Dynamic ||
        !it->second.dyn->residual)
      return;
    auto origin = conditions.find(it->second.dyn->residual);
    if (origin == conditions.end() || !origin->second.getDefiningOp() ||
        onCycle(origin->second.getDefiningOp()->getBlock()))
      return;
    auto known = values.find(origin->second);
    if (known == values.end() || known->second.kind != PValue::Kind::Dynamic ||
        known->second.dyn->residual != it->second.dyn->residual)
      return;
    refine(p, origin->second, taken);
    return;
  }
  // A merge drops the values that are dead after the condition. A dropped
  // constant is evaluated again, and another dropped value is not refined.
  auto lookup = [&](Value v) -> std::optional<PValue> {
    auto &values = p.frames.back()->values;
    auto it = values.find(v);
    if (it != values.end())
      return it->second;
    Operation *constant = v.getDefiningOp();
    SmallVector<RuntimeValue> results;
    if (constant && constant->hasTrait<OpTrait::ConstantLike>() &&
        machine.evaluate(*constant, {}, results) && results.size() == 1)
      return PValue::of(results.front());
    return std::nullopt;
  };
  if (auto x = dyn_cast<arith::XOrIOp>(def)) {
    std::optional<PValue> found = lookup(x.getRhs());
    if (!found)
      return;
    PValue rhs = *found;
    if (rhs.isStatic() && !rhs.value.isUnspecified() && rhs.value.getBool())
      refine(p, x.getLhs(), !taken);
    return;
  }
  // A conjunction that is false, or a disjunction that is true, decides an
  // operand whose other operand is static.
  auto isStatic = [&](Value v, bool value) {
    std::optional<PValue> found = lookup(v);
    return found && found->isStatic() && !found->value.isUnspecified() &&
           found->value.getBool() == value;
  };
  if (auto a = dyn_cast<arith::AndIOp>(def)) {
    if (taken) {
      refine(p, a.getLhs(), true);
      refine(p, a.getRhs(), true);
    } else if (isStatic(a.getLhs(), true)) {
      refine(p, a.getRhs(), false);
    } else if (isStatic(a.getRhs(), true)) {
      refine(p, a.getLhs(), false);
    }
    return;
  }
  if (auto o = dyn_cast<arith::OrIOp>(def)) {
    if (!taken) {
      refine(p, o.getLhs(), false);
      refine(p, o.getRhs(), false);
    } else if (isStatic(o.getLhs(), false)) {
      refine(p, o.getRhs(), true);
    } else if (isStatic(o.getRhs(), false)) {
      refine(p, o.getLhs(), true);
    }
    return;
  }
  // A boolean compared with a static boolean for equality is decided by the
  // branch, so later tests of it fold.
  if (auto cmp = dyn_cast<arith::CmpIOp>(def)) {
    bool eq = cmp.getPredicate() == arith::CmpIPredicate::eq;
    if (!cmp.getLhs().getType().isInteger(1) ||
        (!eq && cmp.getPredicate() != arith::CmpIPredicate::ne))
      return;
    Value other = cmp.getLhs();
    std::optional<PValue> known = lookup(cmp.getRhs());
    if (!known || !known->isStatic() || known->value.isUnspecified()) {
      other = cmp.getRhs();
      known = lookup(cmp.getLhs());
    }
    if (!known || !known->isStatic() || known->value.isUnspecified())
      return;
    std::optional<PValue> found = lookup(other);
    if (!found || found->isStatic())
      return;
    bool value = known->value.getBool() == (taken == eq);
    PValue decided = PValue::of(RuntimeValue::boolean(value));
    if (found->kind == PValue::Kind::Dynamic && found->dyn->residual)
      decided = decided.from(found->dyn->residual);
    refine(p, other, value);
    setRefined(p, other, decided);
    return;
  }
  if (auto cmp = dyn_cast<ap::RealCmpOp>(def)) {
    // A real compared with zero has the sign the comparison decides. A real
    // that is zero has the same value with either sign.
    std::optional<PValue> la = lookup(cmp.getLhs()), lb = lookup(cmp.getRhs());
    if (!la || !lb)
      return;
    auto zero = [](const PValue &v) {
      return v.isStatic() && v.value.getKind() == RuntimeValue::Kind::Real &&
             v.value.getReal().numerator.isZero();
    };
    Value x = cmp.getLhs();
    PValue px = *la;
    bool below;
    switch (cmp.getPredicate()) {
    case ap::Predicate::lt:
    case ap::Predicate::le:
      below = true;
      break;
    case ap::Predicate::gt:
    case ap::Predicate::ge:
      below = false;
      break;
    default:
      return;
    }
    if (zero(*la)) {
      x = cmp.getRhs();
      px = *lb;
      below = !below;
    } else if (!zero(*lb)) {
      return;
    }
    if (px.kind != PValue::Kind::Real || px.real->sign.isStatic())
      return;
    RealParts parts = *px.real;
    parts.sign = PValue::of(RuntimeValue::boolean(below == taken));
    set(p, x, realValue(parts));
    return;
  }
  if (auto cmp = dyn_cast<ap::IntCmpOp>(def)) {
    Value lhs = cmp.getLhs(), rhs = cmp.getRhs();
    ap::Predicate pred = cmp.getPredicate();
    std::optional<PValue> la = lookup(lhs), lb = lookup(rhs);
    if (!la || !lb)
      return;
    PValue a = *la, b = *lb;
    if (a.isStatic() && !b.isStatic()) {
      std::swap(lhs, rhs);
      std::swap(a, b);
      switch (pred) {
      case ap::Predicate::lt:
        pred = ap::Predicate::gt;
        break;
      case ap::Predicate::le:
        pred = ap::Predicate::ge;
        break;
      case ap::Predicate::gt:
        pred = ap::Predicate::lt;
        break;
      case ap::Predicate::ge:
        pred = ap::Predicate::le;
        break;
      default:
        break;
      }
    }
    if (!b.isStatic() || b.value.getKind() != RuntimeValue::Kind::Int ||
        a.kind != PValue::Kind::Dynamic || !a.dyn->range)
      return;
    if (!taken) {
      switch (pred) {
      case ap::Predicate::eq:
        pred = ap::Predicate::ne;
        break;
      case ap::Predicate::ne:
        pred = ap::Predicate::eq;
        break;
      case ap::Predicate::lt:
        pred = ap::Predicate::ge;
        break;
      case ap::Predicate::le:
        pred = ap::Predicate::gt;
        break;
      case ap::Predicate::gt:
        pred = ap::Predicate::le;
        break;
      case ap::Predicate::ge:
        pred = ap::Predicate::lt;
        break;
      }
    }
    const APInt &c = b.value.getInt();
    Interval r = *a.dyn->range;
    APInt one = num::integer(1);
    switch (pred) {
    case ap::Predicate::eq:
      r = point(c);
      break;
    case ap::Predicate::ne:
      if (num::compare(r.lo, c) == 0)
        r.lo = num::add(r.lo, one);
      else if (num::compare(r.hi, c) == 0)
        r.hi = num::sub(r.hi, one);
      break;
    case ap::Predicate::lt:
      r.hi = minOf(r.hi, num::sub(c, one));
      break;
    case ap::Predicate::le:
      r.hi = minOf(r.hi, c);
      break;
    case ap::Predicate::gt:
      r.lo = maxOf(r.lo, num::add(c, one));
      break;
    case ap::Predicate::ge:
      r.lo = maxOf(r.lo, c);
      break;
    }
    if (num::compare(r.lo, r.hi) > 0)
      return;
    refineInt(p, lhs, r);
    return;
  }
  if (auto cmp = dyn_cast<ap::BitsCmpOp>(def)) {
    Value lhs = cmp.getLhs(), rhs = cmp.getRhs();
    std::optional<PValue> la = lookup(lhs), lb = lookup(rhs);
    if (!la || !lb)
      return;
    PValue a = *la, b = *lb;
    if (a.isStatic() && !b.isStatic()) {
      std::swap(lhs, rhs);
      std::swap(a, b);
    }
    if (!b.isStatic() || b.value.getKind() != RuntimeValue::Kind::Bits ||
        a.isStatic())
      return;
    bool isEqual = (cmp.getPredicate() == ap::Predicate::eq) == taken;
    Value origin;
    if (a.kind == PValue::Kind::Dynamic && a.dyn->segments.size() == 1 &&
        !a.dyn->segments.front().constant && a.dyn->segments.front().low == 0 &&
        a.dyn->segments.front().width ==
            a.dyn->segments.front().residual.getType().getIntOrFloatBitWidth())
      origin = a.dyn->segments.front().residual;
    if (isEqual)
      set(p, lhs, PValue::of(b.value).from(origin));
    else if (b.value.getBits().getBitWidth() == 1)
      set(p, lhs,
          PValue::of(RuntimeValue::bits(~b.value.getBits())).from(origin));
    return;
  }
  if (auto eq = dyn_cast<ISA::EnumEqOp>(def)) {
    Value lhs = eq.getLhs(), rhs = eq.getRhs();
    std::optional<PValue> la = lookup(lhs), lb = lookup(rhs);
    if (!la || !lb)
      return;
    PValue a = *la, b = *lb;
    if (a.isStatic() && !b.isStatic()) {
      std::swap(lhs, rhs);
      std::swap(a, b);
    }
    // An enumeration input narrows for the later reads of the path too, so
    // the input the value holds is found before it is read.
    std::optional<unsigned> input;
    if (a.kind == PValue::Kind::Unread) {
      input = a.input;
      a = scalar(p, a, lhs.getType(), eq.getLoc());
    } else if (a.kind == PValue::Kind::Dynamic && a.dyn->residual) {
      auto arg = dyn_cast<BlockArgument>(a.dyn->residual);
      if (arg && arg.getOwner() == entry)
        for (auto [i, info] : llvm::enumerate(inputs))
          if (info.argument == a.dyn->residual) {
            input = i;
            break;
          }
    }
    auto narrow = [&](PValue nv) {
      setRefined(p, lhs, nv);
      if (input)
        p.narrowed[*input] = nv;
    };
    if (taken && b.isStatic() && !a.isStatic())
      narrow(PValue::of(b.value).from(a.kind == PValue::Kind::Dynamic
                                          ? a.dyn->residual
                                          : Value()));
    // A label that the branch rules out leaves the possible labels.
    if (!taken && b.isStatic() &&
        b.value.getKind() == RuntimeValue::Kind::Label &&
        a.kind == PValue::Kind::Dynamic) {
      Dyn rest = *a.dyn;
      // Without known labels, the value may hold the labels the
      // configuration allows for its input, or else any label of its type.
      if (!rest.labels && input && inputs[*input].labels)
        rest.labels = inputs[*input].labels;
      if (!rest.labels) {
        auto enumType = dyn_cast<ISA::EnumType>(lhs.getType());
        if (!enumType)
          return;
        rest.labels.emplace();
        for (unsigned i = 0, e = enumType.getLabels().size(); i < e; ++i)
          rest.labels->push_back(i);
      }
      llvm::erase(*rest.labels, b.value.getLabel());
      if (rest.labels->size() == 1)
        narrow(PValue::of(RuntimeValue::label(rest.labels->front()))
                   .from(a.dyn->residual));
      else
        narrow(PValue::dynamic(std::move(rest)));
    }
  }
}

/// Sets a value that a branch refines, and the field of the structure it was
/// extracted from, which a later extraction reads.
void Specializer::setRefined(Path &p, Value v, PValue nv) {
  set(p, v, nv);
  auto extract = v.getDefiningOp<hw::StructExtractOp>();
  if (!extract)
    return;
  auto &values = p.frames.back()->values;
  auto it = values.find(extract.getInput());
  if (it == values.end())
    return;
  std::optional<SmallVector<PValue>> elements =
      elementsOf(it->second, extract.getInput().getType());
  if (!elements || extract.getFieldIndex() >= elements->size())
    return;
  (*elements)[extract.getFieldIndex()] = nv;
  setRefined(p, extract.getInput(),
             PValue::aggregate(
                 std::vector<PValue>(elements->begin(), elements->end())));
}

/// Narrows the range of an integer, and of the operand it is computed from
/// with a static value by an addition, a subtraction, a maximum, or a
/// minimum.
void Specializer::refineInt(Path &p, Value v, Interval r) {
  auto &values = p.frames.back()->values;
  auto it = values.find(v);
  if (it == values.end() || it->second.kind != PValue::Kind::Dynamic ||
      !it->second.dyn->range)
    return;
  Interval current = *it->second.dyn->range;
  r = {maxOf(r.lo, current.lo), minOf(r.hi, current.hi)};
  if (num::compare(r.lo, r.hi) > 0)
    return;
  set(p, v, intValue(it->second.dyn->residual, r));
  Operation *def = v.getDefiningOp();
  if (!def || def->getNumOperands() != 2)
    return;
  auto value = [&](Value x) -> std::optional<APInt> {
    auto found = values.find(x);
    if (found != values.end() && found->second.isStatic() &&
        found->second.value.getKind() == RuntimeValue::Kind::Int)
      return found->second.value.getInt();
    return std::nullopt;
  };
  Value x = def->getOperand(0), y = def->getOperand(1);
  std::optional<APInt> cx = value(x), cy = value(y);
  if (cx && cy)
    return;
  Value other = cx ? y : x;
  std::optional<APInt> c = cx ? cx : cy;
  if (!c)
    return;
  auto unbounded = [&](Value u) -> std::optional<Interval> {
    auto found = values.find(u);
    if (found == values.end())
      return std::nullopt;
    return rangeOf(found->second);
  };
  std::optional<Interval> o = unbounded(other);
  if (!o)
    return;
  if (isa<ap::IntAddOp>(def)) {
    refineInt(p, other, {num::sub(r.lo, *c), num::sub(r.hi, *c)});
  } else if (isa<ap::IntSubOp>(def)) {
    if (cy)
      refineInt(p, other, {num::add(r.lo, *c), num::add(r.hi, *c)});
    else
      refineInt(p, other, {num::sub(*c, r.hi), num::sub(*c, r.lo)});
  } else if (isa<ap::IntMaxOp>(def)) {
    // max(o, c) lies in r, so o is at most the top of r, and at least its
    // bottom when that is above c.
    APInt lo = num::compare(r.lo, *c) > 0 ? r.lo : o->lo;
    refineInt(p, other, {lo, r.hi});
  } else if (isa<ap::IntMinOp>(def)) {
    APInt hi = num::compare(r.hi, *c) < 0 ? r.hi : o->hi;
    refineInt(p, other, {r.lo, hi});
  }
}

Step Specializer::unwind(Path &p, PValue exception, Location loc) {
  while (true) {
    p.frames.pop_back();
    if (p.frames.empty()) {
      Exit exit{p, "", {}, std::nullopt, {}};
      if (exception.isStatic()) {
        exit.exceptionType = exception.value.getExceptionType();
        exit.payload = PValue::of(exception.value.getPayload());
      } else {
        exit.exceptionType = exception.name;
        exit.payload = *exception.payload;
      }
      exit.outcome = "Exception_" + exit.exceptionType.str();
      exits.push_back(std::move(exit));
      return Step::Terminated;
    }
    Frame &caller = top(p);
    Operation *pending = caller.pending;
    caller.pending = nullptr;
    if (auto invoke = dyn_cast<ISA::InvokeOp>(pending)) {
      SmallVector<PValue> args{exception};
      for (PValue &v : values(p, invoke.getUnwindDestOperands()))
        args.push_back(v);
      enter(p, invoke.getUnwindDest(), args);
      return Step::Continue;
    }
  }
}

Step Specializer::call(Path &p, Operation &op, StringRef calleeName,
                       SmallVector<PValue> args) {
  auto callee = symbols.lookup<func::FuncOp>(calleeName);
  if (!callee) {
    fail(op.getLoc(), "call to an unknown function @" + calleeName);
    return Step::Failed;
  }
  auto finish = [&](ArrayRef<PValue> results) {
    for (auto [r, v] : llvm::zip(op.getResults(), results))
      set(p, r, v);
    if (auto invoke = dyn_cast<ISA::InvokeOp>(op))
      enter(p, invoke.getNormalDest(),
            values(p, invoke.getNormalDestOperands()));
    return failed ? Step::Failed : Step::Continue;
  };
  SmallVector<const RuntimeValue *> statics;
  for (PValue &a : args)
    statics.push_back(a.isStatic() ? &a.value : nullptr);
  ConfiguredCall decision = decideCall(config, callee, statics);
  switch (decision.kind) {
  case ConfiguredCall::Kind::Value:
    // A value that breaks a fact about the result would make the path
    // infeasible.
    for (Value r : op.getResults())
      if (!fitsFacts(p, decision.value, r, &op)) {
        fail(op.getLoc(), "invalid value for implementation choice \"" +
                              decision.choice + "\"");
        return Step::Failed;
      }
    return finish({PValue::of(decision.value)});
  case ConfiguredCall::Kind::Choice: {
    Type type = callee.getResultTypes().front();
    Type target;
    if (type.isInteger(1)) {
      target = type;
    } else if (llvm::isa<ap::BitsType>(type)) {
      StringRef name = baseName(calleeName);
      unsigned width = 0;
      if (name == "ImpDefBit") {
        width = 1;
      } else if (!args.empty() && args.front().isStatic() &&
                 args.front().value.getKind() == RuntimeValue::Kind::Int) {
        width = args.front().value.getInt().getZExtValue();
      }
      if (width == 0) {
        fail(op.getLoc(), "implementation choice of unknown width");
        return Step::Failed;
      }
      target = builder.getIntegerType(width);
    } else {
      fail(op.getLoc(), "implementation choice \"" + decision.choice +
                            "\" needs a value in the configuration");
      return Step::Failed;
    }
    Value &arg = choices[decision.choice];
    if (!arg)
      arg = addArgument(target, "impdef:" + decision.choice, std::nullopt,
                        op.getLoc());
    PValue result =
        type.isInteger(1) ? PValue::dynamic(Dyn{arg, {}, {}}) : bitsOf(p, arg);
    return finish({result});
  }
  case ConfiguredCall::Kind::Cut: {
    SmallVector<Value> operands;
    SmallVector<Attribute> names;
    SmallVector<int64_t> parameters;
    for (auto [i, a] : llvm::enumerate(args)) {
      Type type = callee.getArgumentTypes()[i];
      if (callee.getArgAttr(i, "isa.parameter")) {
        if (a.fixed) {
          fail(op.getLoc(), "a parameter of the cut @" + baseName(calleeName) +
                                " depends on an ARBITRARY integer without a "
                                "range");
          return Step::Failed;
        }
        // A dynamic parameter is split on, like a dynamic width.
        if (!a.isStatic()) {
          needStatic(
              p, op, i,
              scalar(p, a, ap::IntType::get(op.getContext()), op.getLoc()),
              "a parameter of the cut @" + baseName(calleeName).str());
          return splitRequest && !failed ? Step::Split : Step::Failed;
        }
        std::optional<int64_t> value;
        if (a.isStatic() && a.value.getKind() == RuntimeValue::Kind::Int &&
            a.value.getInt().getSignificantBits() <= 64)
          value = a.value.getInt().getSExtValue();
        if (!value) {
          fail(op.getLoc(), "a parameter of the cut @" + baseName(calleeName) +
                                " is not static");
          return Step::Failed;
        }
        parameters.push_back(*value);
        continue;
      }
      // A field that is unspecified, such as the payload of an inactive
      // constructor, may have no residual type, and unionType gives it one.
      Type target = typeOf(a, type);
      if (!target && llvm::isa<hw::StructType>(type))
        target = unionType({a}, type);
      if (failed)
        return Step::Failed;
      Value v = materialize(p, a, type, target, op.getLoc());
      if (!v)
        return Step::Failed;
      operands.push_back(v);
      auto name = callee.getArgAttrOfType<StringAttr>(i, "isa.name");
      names.push_back(name ? name : StringAttr::get(op.getContext()));
    }
    // A cut that does not return has no results to type.
    bool noreturn =
        callee->hasAttr("isa.qualifier") &&
        callee->getAttrOfType<StringAttr>("isa.qualifier").getValue() ==
            "noreturn";
    SmallVector<Type> resultTypes;
    SmallVector<std::optional<Interval>> ranges;
    for (Value r : noreturn ? ValueRange() : ValueRange(op.getResults())) {
      Type t = cutResultType(p, r, r.getType(), &op, ranges);
      if (!t) {
        if (splitRequest && !failed)
          return Step::Split;
        if (!failed)
          fail(op.getLoc(), "the result of a cut has no static type");
        return Step::Failed;
      }
      resultTypes.push_back(t);
    }
    OpBuilder b = at(p);
    auto cut = ISA::CutOp::create(
        b, op.getLoc(), resultTypes, baseName(calleeName), operands,
        callee->hasAttr("isa.setter"),
        parameters.empty() ? DenseI64ArrayAttr()
                           : b.getDenseI64ArrayAttr(parameters));
    if (llvm::any_of(names, [](Attribute n) {
          return !llvm::cast<StringAttr>(n).getValue().empty();
        }))
      cut->setAttr("isa.names", b.getArrayAttr(names));
    // The ranges of the integer scalars of the results, in order, which a
    // cut must respect.
    if (llvm::any_of(ranges, [](const auto &r) { return r.has_value(); })) {
      SmallVector<Attribute> attrs;
      for (const std::optional<Interval> &r : ranges)
        attrs.push_back(r ? Attribute(b.getArrayAttr(
                                {ap::IntAttr::get(b.getContext(), r->lo),
                                 ap::IntAttr::get(b.getContext(), r->hi)}))
                          : Attribute(b.getUnitAttr()));
      cut->setAttr("isa.ranges", b.getArrayAttr(attrs));
    }
    if (noreturn) {
      exitWith(p, "Cut_" + baseName(calleeName).str());
      return Step::Terminated;
    }
    size_t scalar = 0;
    std::function<PValue(Value, Type)> lift = [&](Value r,
                                                  Type type) -> PValue {
      if (!llvm::isa<hw::StructType>(type))
        ++scalar;
      if (llvm::isa<ap::BitsType>(type))
        return bitsOf(p, r);
      if (llvm::isa<ap::IntType>(type)) {
        if (scalar <= ranges.size() && ranges[scalar - 1])
          return intValue(r, *ranges[scalar - 1]);
        unsigned width = r.getType().getIntOrFloatBitWidth();
        return intValue(r, {APInt::getSignedMinValue(width).sext(width + 1),
                            APInt::getSignedMaxValue(width).sext(width + 1)});
      }
      if (auto structType = llvm::dyn_cast<hw::StructType>(type)) {
        std::vector<PValue> fields;
        OpBuilder b = at(p);
        for (auto [i, field] : llvm::enumerate(structType.getElements())) {
          Value f = hw::StructExtractOp::create(b, op.getLoc(), r, field.name);
          fields.push_back(lift(f, field.type));
        }
        return PValue::aggregate(std::move(fields));
      }
      return PValue::dynamic(Dyn{r, {}, {}});
    };
    SmallVector<PValue> results;
    for (auto [r, type] : llvm::zip(cut.getResults(), op.getResultTypes()))
      results.push_back(lift(r, type));
    return finish(results);
  }
  case ConfiguredCall::Kind::Invalid:
    fail(op.getLoc(),
         "invalid value for implementation choice \"" + decision.choice + "\"");
    return Step::Failed;
  case ConfiguredCall::Kind::None:
    break;
  }
  if (callee.isExternal()) {
    fail(op.getLoc(), "call to @" + calleeName + ", which has no body");
    return Step::Failed;
  }
  if (p.frames.size() >= options.maxDepth) {
    fail(op.getLoc(), "the call depth limit is reached");
    return Step::Failed;
  }
  if (auto limit = callee->getAttrOfType<ap::IntAttr>("isa.recurse_limit")) {
    unsigned depth = 1;
    for (auto &frame : p.frames)
      depth += frame->func == callee;
    if (num::compare(num::integer(depth), limit.getValue()) > 0) {
      exitWith(p, "Error_LE");
      return Step::Terminated;
    }
  }
  top(p).pending = &op;
  auto frame = std::make_shared<Frame>();
  frame->func = callee;
  p.frames.push_back(frame);
  enter(p, &callee.getBody().front(), args);
  return Step::Continue;
}

Step Specializer::step(Path &p, Operation &op) {
  Location loc = op.getLoc();
  if (auto c = dyn_cast<func::CallOp>(op))
    return call(p, op, c.getCallee(), values(p, c.getOperands()));
  if (auto c = dyn_cast<ISA::InvokeOp>(op))
    return call(p, op, c.getCallee(), values(p, c.getCalleeOperands()));
  if (auto r = dyn_cast<func::ReturnOp>(op)) {
    SmallVector<PValue> results = values(p, r.getOperands());
    p.frames.pop_back();
    if (p.frames.empty()) {
      exitWith(p, "Retired");
      if (typedRoot)
        exits.back().results = std::move(results);
      return Step::Terminated;
    }
    Frame &caller = top(p);
    Operation *pending = caller.pending;
    caller.pending = nullptr;
    for (auto [res, v] : llvm::zip(pending->getResults(), results))
      caller.values[res] = v;
    if (auto invoke = dyn_cast<ISA::InvokeOp>(pending))
      enter(p, invoke.getNormalDest(),
            values(p, invoke.getNormalDestOperands()));
    return Step::Continue;
  }
  if (auto br = dyn_cast<cf::BranchOp>(op)) {
    enter(p, br.getDest(), values(p, br.getDestOperands()));
    return Step::Continue;
  }
  if (auto t = dyn_cast<ISA::ThrowOp>(op))
    return unwind(p, get(p, t.getException()), loc);
  if (auto u = dyn_cast<ISA::UnreachableOp>(op)) {
    exitWith(p, "Error_" + ISA::stringifyErrorCode(u.getCode()).str());
    return Step::Terminated;
  }
  if (auto a = dyn_cast<ISA::AssertOp>(op)) {
    PValue c = get(p, a.getCondition());
    std::string outcome = "Error_" + ISA::stringifyErrorCode(a.getCode()).str();
    if (c.fixed) {
      fail(loc, "assertion of an ARBITRARY integer without a range");
      return Step::Failed;
    }
    if (c.isStatic()) {
      if (c.value.isUnspecified()) {
        fail(loc, "assertion of an unspecified value");
        return Step::Failed;
      }
      if (c.value.getBool())
        return Step::Continue;
      exitWith(p, outcome);
      return Step::Terminated;
    }
    Value condition = materialize(p, c, a.getCondition().getType(), {}, loc);
    if (!condition)
      return Step::Failed;
    Block *ok = new Block(), *bad = new Block();
    function.getBody().push_back(ok);
    function.getBody().push_back(bad);
    OpBuilder b = at(p);
    cf::CondBranchOp::create(b, loc, condition, ok, bad);
    Path failing = p;
    failing.insert = bad;
    exitWith(failing, outcome);
    p.insert = ok;
    p.facts.push_back({condition, true});
    refine(p, a.getCondition(), true);
    return Step::Continue;
  }
  if (auto ref = dyn_cast<var::GlobalRefOp>(op)) {
    set(p, ref.getRef(), PValue::global(ref.getGlobalAttr().getAttr()));
    return Step::Continue;
  }
  if (auto load = dyn_cast<var::LoadOp>(op)) {
    PValue ref = get(p, load.getRef());
    if (ref.kind != PValue::Kind::Global) {
      fail(loc, "local storage that is not promoted");
      return Step::Failed;
    }
    set(p, load.getResult(), readGlobal(p, ref.name));
    return Step::Continue;
  }
  if (auto store = dyn_cast<var::StoreOp>(op)) {
    PValue ref = get(p, store.getRef());
    if (ref.kind != PValue::Kind::Global) {
      fail(loc, "local storage that is not promoted");
      return Step::Failed;
    }
    p.globals[ref.name] = get(p, store.getValue());
    return Step::Continue;
  }
  if (isa<var::LocalOp>(op)) {
    fail(loc, "local storage that is not promoted");
    return Step::Failed;
  }
  if (isa<ISA::PrintOp>(op))
    return Step::Continue;
  if (auto a = dyn_cast<ISA::ArbitraryOp>(op)) {
    if (arbitrary(p, a))
      return Step::Continue;
    return splitRequest && !failed ? Step::Split : Step::Failed;
  }
  if (!isMemoryEffectFree(&op)) {
    fail(loc, "unsupported operation " + op.getName().getStringRef());
    return Step::Failed;
  }
  SmallVector<PValue> operands = values(p, op.getOperands());
  if (infeasible(p, op, operands)) {
    OpBuilder b = at(p);
    ISA::UnreachableOp::create(b, loc, "infeasible path", ISA::ErrorCode::UNR);
    return Step::Terminated;
  }
  // A fixed choice may be data, but may not select a value or decide a
  // shape, and what it computes is a fixed choice too.
  bool fixed = false;
  for (auto [i, v] : llvm::enumerate(operands)) {
    if (!v.fixed)
      continue;
    fixed = true;
    if (decidesShape(op, i)) {
      fail(loc, op.getName().getStringRef() +
                    " depends on an ARBITRARY integer without a range");
      return Step::Failed;
    }
  }
  // Structures, arrays, exceptions, and selections keep the dependence of
  // each element and of the selected value, so they are evaluated by their
  // structure.
  bool structural =
      isa<hw::StructCreateOp, hw::StructExtractOp, hw::StructInjectOp,
          hw::StructExplodeOp, ISA::ArrayFillOp, ISA::ArrayGetOp,
          ISA::ArraySetOp, ISA::ExceptionCreateOp, ISA::ExceptionPayloadOp,
          arith::SelectOp>(op);
  auto markFixed = [&] {
    if (!fixed || structural)
      return;
    for (Value r : op.getResults()) {
      PValue v = get(p, r);
      v.fixed = true;
      set(p, r, v);
    }
  };
  if (!(fixed && structural) &&
      llvm::all_of(operands, [](const PValue &v) { return v.isStatic(); })) {
    SmallVector<RuntimeValue> statics, results;
    for (PValue &v : operands)
      statics.push_back(v.value);
    if (!machine.evaluate(op, statics, results)) {
      fail(loc,
           "static evaluation of " + op.getName().getStringRef() + " failed");
      return Step::Failed;
    }
    for (auto [r, v] : llvm::zip(op.getResults(), results))
      set(p, r, PValue::of(v));
    markFixed();
    return Step::Continue;
  }
  if (dynamicOp(p, op, operands)) {
    markFixed();
    // Only an operation that computes a new residual value records it, so a
    // condition passed through a block argument is refined through that
    // operation.
    if (op.getNumResults() == 1 && op.getResult(0).getType().isInteger(1)) {
      PValue c = get(p, op.getResult(0));
      auto forwards = [&](Value operand) {
        PValue o = get(p, operand);
        return o.kind == PValue::Kind::Dynamic &&
               o.dyn->residual == c.dyn->residual;
      };
      if (c.kind == PValue::Kind::Dynamic && c.dyn->residual &&
          llvm::none_of(op.getOperands(), forwards))
        conditions[c.dyn->residual] = op.getResult(0);
    }
    return Step::Continue;
  }
  return splitRequest && !failed ? Step::Split : Step::Failed;
}

/// Returns whether a dynamic integer takes few enough values in a range to
/// split on.
bool Specializer::fewValues(const PValue &v, const Interval &range) {
  if (num::compare(num::sub(range.hi, range.lo), num::integer(128)) < 0)
    return true;
  if (v.kind != PValue::Kind::Dynamic || !v.dyn->residual)
    return false;
  std::optional<SmallVector<APInt>> values = imageOf(v.dyn->residual, range);
  return values && values->size() <= 256;
}

/// Requests a split on every value an integer takes, so that each copy runs
/// the operation with its value, including values the operation rejects.
bool Specializer::needStatic(Path &p, Operation &op, unsigned operand,
                             const PValue &v, StringRef what) {
  std::optional<Interval> r = rangeOf(v);
  if (!r || v.kind != PValue::Kind::Dynamic)
    return fail(op.getLoc(), what + " without a bounded range");
  if (!fewValues(v, *r))
    return fail(op.getLoc(), what + " with too many possible values to split");
  splitRequest = {v, *r};
  return false;
}

/// Evaluates a residual value from the values assigned to some residual
/// values, or returns nullopt when it depends on other values.
std::optional<RuntimeValue> Specializer::evaluateResidual(
    Value v, const DenseMap<Value, RuntimeValue> &assignment,
    DenseMap<Value, std::optional<RuntimeValue>> &memo) {
  auto known = assignment.find(v);
  if (known != assignment.end())
    return known->second;
  auto it = memo.find(v);
  if (it != memo.end())
    return it->second;
  memo[v] = std::nullopt;
  Operation *def = v.getDefiningOp();
  if (!def || def->getNumResults() != 1 || !isMemoryEffectFree(def))
    return std::nullopt;
  SmallVector<RuntimeValue> operands, results;
  for (Value operand : def->getOperands()) {
    std::optional<RuntimeValue> r = evaluateResidual(operand, assignment, memo);
    if (!r)
      return std::nullopt;
    operands.push_back(*r);
  }
  if (!machine.evaluate(*def, operands, results) || results.empty() ||
      results.front().isUnspecified())
    return std::nullopt;
  memo[v] = results.front();
  return results.front();
}

/// Collects the residual values a residual value depends on that are block
/// arguments or results of operations with effects. `closed` becomes false
/// when one of them is not an argument of the function.
void Specializer::collectSources(Value v, llvm::SetVector<Value> &sources,
                                 bool &closed, DenseSet<Value> &seen) {
  if (!seen.insert(v).second)
    return;
  Operation *def = v.getDefiningOp();
  if (!def) {
    if (llvm::cast<BlockArgument>(v).getOwner() != entry)
      closed = false;
    sources.insert(v);
    return;
  }
  if (!isMemoryEffectFree(def)) {
    closed = false;
    sources.insert(v);
    return;
  }
  if (auto extract = dyn_cast<comb::ExtractOp>(def)) {
    auto arg = dyn_cast<BlockArgument>(extract.getInput());
    if (arg && arg.getOwner() == entry) {
      sources.insert(v);
      return;
    }
  }
  for (Value operand : def->getOperands())
    collectSources(operand, sources, closed, seen);
}

/// Returns the integers in a range that a residual value can take, when
/// they are few.
std::optional<SmallVector<APInt>> Specializer::imageOf(Value residual,
                                                       const Interval &range) {
  DenseSet<Value> visiting;
  DenseMap<Value, std::optional<SmallVector<APInt>>> memo;
  std::optional<SmallVector<APInt>> possible =
      possibleValues(residual, visiting, memo);
  if (!possible)
    return std::nullopt;
  bool isSigned = num::compare(range.lo, num::integer(0)) < 0;
  SmallVector<APInt> values;
  for (const APInt &bits : *possible) {
    std::optional<APInt> k =
        isSigned ? num::toSInt(bits) : std::optional(num::toUInt(bits));
    if (!k)
      return std::nullopt;
    if (num::compare(*k, range.lo) >= 0 && num::compare(*k, range.hi) <= 0)
      values.push_back(*k);
  }
  llvm::sort(values, [](const APInt &a, const APInt &b) {
    return num::compare(a, b) < 0;
  });
  if (values.empty())
    return std::nullopt;
  return values;
}

/// Returns the distinct values a residual value can take, when its sources
/// have few values together. An argument of the entry block, or a part of
/// one, can take every value of its width, and an argument of another block
/// can take the values its predecessors pass.
std::optional<SmallVector<APInt>> Specializer::possibleValues(
    Value v, DenseSet<Value> &visiting,
    DenseMap<Value, std::optional<SmallVector<APInt>>> &memo) {
  auto known = memo.find(v);
  if (known != memo.end())
    return known->second;
  std::optional<SmallVector<APInt>> values =
      possibleValuesOf(v, visiting, memo);
  memo[v] = values;
  return values;
}

std::optional<SmallVector<APInt>> Specializer::possibleValuesOf(
    Value v, DenseSet<Value> &visiting,
    DenseMap<Value, std::optional<SmallVector<APInt>>> &memo) {
  constexpr uint64_t kMaxAssignments = 4096;
  llvm::SetVector<Value> sources;
  bool closed = true;
  DenseSet<Value> seen;
  collectSources(v, sources, closed, seen);
  SmallVector<SmallVector<APInt>> domains;
  uint64_t total = 1;
  for (Value source : sources) {
    if (!source.getType().isSignlessInteger())
      return std::nullopt;
    unsigned width = source.getType().getIntOrFloatBitWidth();
    auto arg = dyn_cast<BlockArgument>(source);
    SmallVector<APInt> domain;
    if (!arg && !source.getDefiningOp<comb::ExtractOp>())
      return std::nullopt;
    if (!arg || arg.getOwner() == entry) {
      if (width > 12)
        return std::nullopt;
      for (uint64_t a = 0; a < (uint64_t(1) << width); ++a)
        domain.push_back(APInt(width, a));
    } else {
      if (!visiting.insert(arg).second)
        return std::nullopt;
      Block *block = arg.getOwner();
      for (auto it = block->pred_begin(); it != block->pred_end(); ++it) {
        auto branch = dyn_cast<BranchOpInterface>((*it)->getTerminator());
        if (!branch)
          return std::nullopt;
        SuccessorOperands operands =
            branch.getSuccessorOperands(it.getSuccessorIndex());
        if (operands.isOperandProduced(arg.getArgNumber()))
          return std::nullopt;
        Value incoming = operands[arg.getArgNumber()];
        std::optional<SmallVector<APInt>> values =
            possibleValues(incoming, visiting, memo);
        if (!values)
          return std::nullopt;
        for (const APInt &value : *values)
          if (!llvm::is_contained(domain, value))
            domain.push_back(value);
        if (domain.size() > kMaxAssignments)
          return std::nullopt;
      }
      visiting.erase(arg);
      if (domain.empty())
        return std::nullopt;
    }
    total *= domain.size();
    if (total > kMaxAssignments)
      return std::nullopt;
    domains.push_back(std::move(domain));
  }
  SmallVector<APInt> values;
  for (uint64_t a = 0; a < total; ++a) {
    DenseMap<Value, RuntimeValue> assignment;
    uint64_t rest = a;
    for (auto [source, domain] : llvm::zip(sources, domains)) {
      const APInt &bits = domain[rest % domain.size()];
      rest /= domain.size();
      assignment[source] = bits.getBitWidth() == 1
                               ? RuntimeValue::boolean(bits[0])
                               : RuntimeValue::bits(bits);
    }
    DenseMap<Value, std::optional<RuntimeValue>> memo;
    std::optional<RuntimeValue> r = evaluateResidual(v, assignment, memo);
    if (!r)
      return std::nullopt;
    APInt bits = r->getKind() == RuntimeValue::Kind::Bool
                     ? APInt(1, r->getBool())
                     : r->getBits();
    if (!llvm::is_contained(values, bits))
      values.push_back(bits);
  }
  return values;
}

/// Replaces every dynamic value of a path that the assignment determines
/// with its static value, so that all values derived from a split stay
/// consistent.
void Specializer::substitute(Path &p,
                             const DenseMap<Value, RuntimeValue> &assignment) {
  DenseMap<Value, std::optional<RuntimeValue>> memo;
  std::function<PValue(const PValue &, Type)> replaceOne;
  // A value keeps its dependence on a fixed choice.
  std::function<PValue(const PValue &, Type)> replace =
      [&](const PValue &v, Type type) -> PValue {
    PValue r = replaceOne(v, type);
    r.fixed |= v.fixed;
    // A linear form with a term the assignment determines is dropped, since
    // the term would bring back the value the split determined.
    if (r.kind == PValue::Kind::Dynamic && r.linear &&
        llvm::any_of(r.linear->terms, [&](const Linear::Term &t) {
          return evaluateResidual(t.atom.dyn->residual, assignment, memo)
              .has_value();
        }))
      r.linear.reset();
    return r;
  };
  // Whether a replacement changed a value, including the linear form or the
  // parts of a real it holds.
  auto changed = [](const PValue &before, const PValue &after) {
    return before.kind != after.kind || before.linear != after.linear ||
           before.real != after.real;
  };
  replaceOne = [&](const PValue &v, Type type) -> PValue {
    if (v.kind == PValue::Kind::Aggregate) {
      std::vector<PValue> elements;
      bool any = false;
      for (auto [i, e] : llvm::enumerate(*v.elements)) {
        Type element;
        if (auto structType = llvm::dyn_cast<hw::StructType>(type))
          element = structType.getElements()[i].type;
        else if (auto array = llvm::dyn_cast<ISA::ArrayType>(type))
          element = array.getElementType();
        elements.push_back(replace(e, element));
        any |= changed(e, elements.back());
      }
      return any ? PValue::aggregate(std::move(elements)) : v;
    }
    if (v.kind == PValue::Kind::Exception) {
      auto decl = module.lookupSymbol<ISA::ExceptionTypeOp>(v.name);
      PValue payload = replace(*v.payload, decl.getPayload());
      return changed(*v.payload, payload) ? PValue::exception(v.name, payload)
                                          : v;
    }
    if (v.kind == PValue::Kind::Real) {
      // A real whose parts the assignment determines becomes static, and the
      // exponent of another real is replaced like an integer.
      RealParts r = *v.real;
      PValue exponent =
          replace(r.exponent, ap::IntType::get(builder.getContext()));
      bool exponentChanged = changed(r.exponent, exponent);
      r.exponent = exponent;
      PValue kept = exponentChanged ? realValue(r) : v;
      if (r.precision)
        return kept;
      auto value = [&](Value residual) -> std::optional<APInt> {
        if (auto c = residual.getDefiningOp<hw::ConstantOp>())
          return c.getValue();
        std::optional<RuntimeValue> e =
            evaluateResidual(residual, assignment, memo);
        if (!e)
          return std::nullopt;
        if (e->getKind() == RuntimeValue::Kind::Bool)
          return APInt(1, e->getBool());
        if (e->getKind() == RuntimeValue::Kind::Bits)
          return e->getBits();
        return std::nullopt;
      };
      std::optional<APInt> sign =
          r.sign.isStatic() ? std::optional(APInt(1, r.sign.value.getBool()))
                            : value(r.sign.dyn->residual);
      std::optional<APInt> magnitude = value(r.magnitude);
      std::optional<APInt> e;
      if (r.exponent.isStatic())
        e = r.exponent.value.getInt();
      else if (std::optional<APInt> bits = value(r.exponent.dyn->residual))
        e = num::normalize(*bits);
      if (!sign || !magnitude || !e)
        return kept;
      return PValue::of(
          RuntimeValue::real(dyadic(sign->getBoolValue(), *magnitude, *e)));
    }
    if (v.kind != PValue::Kind::Dynamic)
      return v;
    const Dyn &d = *v.dyn;
    if (!d.segments.empty()) {
      SmallVector<Segment> segments;
      bool changed = false;
      for (const Segment &s : d.segments) {
        Segment n = s;
        if (!s.constant)
          if (std::optional<RuntimeValue> r =
                  evaluateResidual(s.residual, assignment, memo)) {
            APInt bits = r->getKind() == RuntimeValue::Kind::Bool
                             ? APInt(1, r->getBool())
                             : r->getBits();
            n.constant = bits.extractBits(s.width, s.low);
            n.residual = nullptr;
            changed = true;
          }
        segments.push_back(n);
      }
      if (!changed)
        return v;
      PValue result = bitsValue(std::move(segments));
      if (d.segments.size() == 1 && d.segments.front().low == 0 &&
          d.segments.front().width ==
              d.segments.front().residual.getType().getIntOrFloatBitWidth())
        result = result.from(d.segments.front().residual);
      return result;
    }
    std::optional<RuntimeValue> r =
        evaluateResidual(d.residual, assignment, memo);
    if (!r)
      return v;
    if (r->getKind() == RuntimeValue::Kind::Bool) {
      if (d.range)
        return PValue::of(RuntimeValue::integer(APInt(1, r->getBool()).sext(2)))
            .from(d.residual);
      return PValue::of(*r).from(d.residual);
    }
    if (r->getKind() == RuntimeValue::Kind::Label)
      return PValue::of(*r).from(d.residual);
    if (r->getKind() == RuntimeValue::Kind::Bits && d.range)
      return PValue::of(RuntimeValue::integer(r->getBits())).from(d.residual);
    return v;
  };
  for (auto &frame : p.frames) {
    bool touched = false;
    for (auto &[key, v] : frame->values)
      if (v.kind != PValue::Kind::Static && v.kind != PValue::Kind::Unread &&
          changed(v, replace(v, key.getType()))) {
        touched = true;
        break;
      }
    if (!touched)
      continue;
    frame = std::make_shared<Frame>(*frame);
    for (auto &[key, v] : frame->values)
      v = replace(v, key.getType());
  }
  for (auto &[name, v] : p.globals)
    v = replace(v, module.lookupSymbol<var::GlobalOp>(name).getType());
}

/// Returns whether a fact is false for the values of a path, which proves
/// that the path never runs, since the type checker proved every fact.
bool Specializer::infeasible(Path &p, Operation &op,
                             ArrayRef<PValue> operands) {
  if (auto assume = dyn_cast<ap::IntAssumeOp>(op)) {
    std::optional<Interval> r = rangeOf(operands[0]);
    if (!r)
      return false;
    bool any = false;
    for (size_t k = 1; k + 1 < operands.size(); k += 2) {
      if (!operands[k].isStatic() || !operands[k + 1].isStatic() ||
          operands[k].value.getKind() != RuntimeValue::Kind::Int ||
          operands[k + 1].value.getKind() != RuntimeValue::Kind::Int)
        return false;
      any |= num::compare(r->hi, operands[k].value.getInt()) >= 0 &&
             num::compare(r->lo, operands[k + 1].value.getInt()) <= 0;
    }
    return !any;
  }
  if (isa<ap::BitsAssumeWidthOp>(op)) {
    const PValue &x = operands[0], &w = operands[1];
    if (!w.isStatic() || w.value.getKind() != RuntimeValue::Kind::Int)
      return false;
    std::optional<unsigned> width;
    if (x.isStatic() && x.value.getKind() == RuntimeValue::Kind::Bits)
      width = x.value.getBits().getBitWidth();
    else if (x.kind == PValue::Kind::Dynamic && !x.dyn->segments.empty())
      width = bitsWidth(*x.dyn);
    return width && num::compare(num::integer(*width), w.value.getInt()) != 0;
  }
  return false;
}

/// Returns whether the values of a path, after a split made some of them
/// static, contradict a fact that the path passed, which proves that the path
/// never runs. Only facts in blocks on no cycle are checked: such a block runs
/// at most once in a frame, and its operands cannot change after it, so the
/// frame holds the values that the fact held.
bool Specializer::contradictsFacts(Path &p) {
  for (auto &frame : p.frames)
    for (auto &[key, value] : frame->values) {
      Operation *op = key.getDefiningOp();
      if (!op || !isa<ap::IntAssumeOp, ap::BitsAssumeWidthOp>(op) ||
          onCycle(op->getBlock()))
        continue;
      SmallVector<PValue> operands{value};
      for (Value operand : op->getOperands().drop_front()) {
        auto it = frame->values.find(operand);
        if (it == frame->values.end())
          break;
        operands.push_back(it->second);
      }
      if (operands.size() == op->getNumOperands() &&
          infeasible(p, *op, operands))
        return true;
    }
  return false;
}

/// Returns the operand a concatenation extends, when its other operand is a
/// constant or copies of the sign bit of that operand.
static Value extensionOperand(comb::ConcatOp concat) {
  if (concat.getInputs().size() != 2)
    return {};
  Value high = concat.getInputs()[0], low = concat.getInputs()[1];
  if (high.getDefiningOp<hw::ConstantOp>())
    return low;
  if (auto replicate = high.getDefiningOp<comb::ReplicateOp>())
    high = replicate.getInput();
  if (auto extract = high.getDefiningOp<comb::ExtractOp>())
    if (extract.getInput() == low)
      return low;
  return {};
}

/// Returns the dynamic integer of fewest values, at most 1024, that a
/// condition of the current frame is computed from outside the innermost
/// loop of the branch on the condition.
std::optional<PValue> Specializer::loopKey(Path &p, Value condition,
                                           Block *branch) {
  std::optional<PValue> best;
  APInt fewest = num::integer(1024);
  SmallVector<Value> work{condition};
  DenseSet<Value> seen;
  auto &values = p.frames.back()->values;
  while (!work.empty()) {
    Value v = work.pop_back_val();
    if (!seen.insert(v).second)
      continue;
    auto it = values.find(v);
    if (it == values.end() || it->second.isStatic())
      continue;
    const PValue &pv = it->second;
    Block *block = isa<BlockArgument>(v) ? cast<BlockArgument>(v).getOwner()
                                         : v.getDefiningOp()->getBlock();
    if (pv.kind == PValue::Kind::Dynamic && pv.dyn->residual && pv.dyn->range &&
        pv.dyn->segments.empty() && !inLoopOf(block, branch)) {
      APInt count = num::sub(pv.dyn->range->hi, pv.dyn->range->lo);
      if (num::compare(count, fewest) < 0) {
        fewest = count;
        best = pv;
      }
    }
    if (Operation *def = v.getDefiningOp())
      if (isMemoryEffectFree(def) || isa<var::LoadOp>(def))
        for (Value operand : def->getOperands())
          work.push_back(operand);
  }
  return best;
}

/// Splits a path on every value of the integer a split request names, with a
/// dispatch in the residual code, and merges the copies where they leave the
/// frame or reach the point this path stops at.
SmallVector<Path> Specializer::split(Path p, Operation &op, Operation *stop,
                                     size_t depth) {
  auto [current, range] = *splitRequest;
  splitRequest.reset();
  Location loc = op.getLoc();
  if (current.kind != PValue::Kind::Dynamic || !current.dyn->residual) {
    fail(loc, "split on a value without a residual form");
    return {};
  }
  // A copy that asks for the split it is a copy of did not determine the
  // value it needs.
  if (!splitting.insert(current.dyn->residual).second) {
    fail(loc, "a split did not determine the value it splits on");
    return {};
  }
  // Split on the arguments the value comes from when they are few bits, and
  // otherwise on the value itself.
  llvm::SetVector<Value> sources;
  bool closed = true;
  DenseSet<Value> seen;
  collectSources(current.dyn->residual, sources, closed, seen);
  unsigned sourceBits = 0;
  for (Value v : sources) {
    if (!v.getType().isSignlessInteger()) {
      closed = false;
      break;
    }
    sourceBits += v.getType().getIntOrFloatBitWidth();
  }
  // The ranges the path knows for residual integers. Values that share a
  // residual value hold all of their ranges.
  DenseMap<Value, Interval> known;
  for (auto &frame : p.frames)
    for (auto &[key, v] : frame->values) {
      if (v.kind != PValue::Kind::Dynamic || !v.dyn->residual || !v.dyn->range)
        continue;
      auto [it, inserted] = known.try_emplace(v.dyn->residual, *v.dyn->range);
      if (!inserted)
        it->second = {maxOf(it->second.lo, v.dyn->range->lo),
                      minOf(it->second.hi, v.dyn->range->hi)};
    }
  auto sourceAssignment = [&](uint64_t a) {
    DenseMap<Value, RuntimeValue> assignment;
    unsigned shift = 0;
    for (Value v : sources) {
      unsigned width = v.getType().getIntOrFloatBitWidth();
      APInt bits(width, (a >> shift) & ((uint64_t(1) << width) - 1));
      assignment[v] = width == 1 ? RuntimeValue::boolean(bits[0])
                                 : RuntimeValue::bits(bits);
      shift += width;
    }
    return assignment;
  };
  // A split on the source bits is taken only when the integer has at least
  // half as many values as there are assignments of the bits, since every
  // assignment of the bits is a copy.
  bool fromSources = closed && sourceBits <= 7;
  if (fromSources) {
    APInt count = num::add(num::sub(range.hi, range.lo), num::integer(1));
    if (auto values = imageOf(current.dyn->residual, range))
      count = num::integer(values->size());
    if (num::compare(num::mul(count, num::integer(2)),
                     num::integer(int64_t(1) << sourceBits)) < 0)
      fromSources = false;
  }
  SmallVector<std::pair<Value, unsigned>> keys;
  if (fromSources) {
    for (Value v : sources)
      keys.push_back({v, v.getType().getIntOrFloatBitWidth()});
  } else {
    // Split on the deepest integer the value is computed from with constants
    // alone, when the path knows its range, so that the values computed from
    // that integer elsewhere become static too.
    Value residual = current.dyn->residual;
    for (Value v = residual; v;) {
      Operation *def = v.getDefiningOp();
      if (!def || !isa<comb::AddOp, comb::SubOp, comb::MulOp, comb::ExtractOp,
                       comb::ConcatOp, comb::ReplicateOp>(def))
        break;
      Value inner;
      for (Value operand : def->getOperands()) {
        if (operand.getDefiningOp<hw::ConstantOp>())
          continue;
        if (inner && inner != operand) {
          inner = nullptr;
          break;
        }
        inner = operand;
      }
      if (auto concat = dyn_cast<comb::ConcatOp>(def))
        inner = extensionOperand(concat);
      if (!inner)
        break;
      auto it = known.find(inner);
      if (it != known.end() &&
          num::compare(num::sub(it->second.hi, it->second.lo),
                       num::integer(128)) < 0) {
        residual = inner;
        range = it->second;
      }
      v = inner;
    }
    keys.push_back({residual, residual.getType().getIntOrFloatBitWidth()});
  }
  SmallVector<DenseMap<Value, RuntimeValue>> assignments;
  if (fromSources) {
    for (uint64_t a = 0; a < (uint64_t(1) << sourceBits); ++a)
      assignments.push_back(sourceAssignment(a));
  } else {
    // The residual values that hold the same integer at another width,
    // through truncations of values known to fit and extensions, take the
    // same value.
    SmallVector<Value> chain{keys.front().first};
    for (Value v = keys.front().first;;) {
      Operation *def = v.getDefiningOp();
      Value next;
      if (auto extract = dyn_cast_or_null<comb::ExtractOp>(def)) {
        // A truncation keeps the integer only when its input fits.
        auto it = known.find(extract.getInput());
        unsigned width = extract.getType().getIntOrFloatBitWidth();
        if (extract.getLowBit() == 0 && it != known.end() &&
            widthOf(it->second) <= width)
          next = extract.getInput();
      } else if (auto concat = dyn_cast_or_null<comb::ConcatOp>(def)) {
        auto zero = concat.getInputs()[0].getDefiningOp<hw::ConstantOp>();
        if (!zero || zero.getValue().isZero())
          next = extensionOperand(concat);
      }
      if (!next || llvm::is_contained(chain, next))
        break;
      chain.push_back(next);
      v = next;
    }
    SmallVector<APInt> values;
    if (auto taken = imageOf(keys.front().first, range))
      values = std::move(*taken);
    else
      for (APInt k = range.lo; num::compare(k, range.hi) <= 0;
           k = num::add(k, num::integer(1)))
        values.push_back(k);
    for (const APInt &k : values) {
      DenseMap<Value, RuntimeValue> assignment;
      for (Value v : chain) {
        unsigned width = v.getType().getIntOrFloatBitWidth();
        assignment[v] = width == 1 ? RuntimeValue::boolean(k[0])
                                   : RuntimeValue::bits(k.sextOrTrunc(width));
      }
      assignments.push_back(std::move(assignment));
    }
  }
  Operation *armStop = p.frames.size() == depth ? stop : nullptr;
  size_t armDepth = p.frames.size();
  SmallVector<Path> arrived;
  Block *dispatch = p.insert;
  for (size_t a = 0; a < assignments.size() && !failed; ++a) {
    Block *arm = dispatch;
    if (a + 1 < assignments.size()) {
      arm = new Block();
      Block *next = new Block();
      function.getBody().push_back(arm);
      function.getBody().push_back(next);
      OpBuilder b = OpBuilder::atBlockEnd(dispatch);
      Value condition;
      for (auto [v, width] : keys) {
        RuntimeValue r = assignments[a].lookup(v);
        APInt bits = r.getKind() == RuntimeValue::Kind::Bool
                         ? APInt(1, r.getBool())
                         : r.getBits();
        Value c = hw::ConstantOp::create(b, loc, bits);
        Value eq = comb::ICmpOp::create(b, loc, comb::ICmpPredicate::eq, v, c);
        condition = condition
                        ? comb::AndOp::create(b, loc, condition, eq).getResult()
                        : eq;
      }
      cf::CondBranchOp::create(b, loc, condition, arm, next);
      dispatch = next;
    }
    Path q = p;
    q.insert = arm;
    // An assignment that contradicts a condition the path assumes, or puts
    // an integer outside the range the path knows for it, never runs.
    DenseMap<Value, std::optional<RuntimeValue>> memo;
    bool contradicts = llvm::any_of(q.facts, [&](auto &fact) {
      std::optional<RuntimeValue> r =
          evaluateResidual(fact.first, assignments[a], memo);
      return r && r->getKind() == RuntimeValue::Kind::Bool &&
             r->getBool() != fact.second;
    });
    for (auto &[residual, interval] : known) {
      if (contradicts)
        break;
      std::optional<RuntimeValue> r =
          evaluateResidual(residual, assignments[a], memo);
      if (!r)
        continue;
      // An integer residual is two's complement at its own width.
      APInt value;
      if (r->getKind() == RuntimeValue::Kind::Bool)
        value = num::integer(r->getBool() ? -1 : 0);
      else if (r->getKind() == RuntimeValue::Kind::Bits &&
               r->getBits().getBitWidth() > 0)
        value = num::normalize(r->getBits());
      else
        continue;
      contradicts = num::compare(value, interval.lo) < 0 ||
                    num::compare(value, interval.hi) > 0;
    }
    if (contradicts) {
      OpBuilder b = OpBuilder::atBlockEnd(arm);
      ISA::UnreachableOp::create(b, loc, "infeasible path",
                                 ISA::ErrorCode::UNR);
      continue;
    }
    substitute(q, assignments[a]);
    if (contradictsFacts(q)) {
      OpBuilder b = OpBuilder::atBlockEnd(arm);
      ISA::UnreachableOp::create(b, loc, "infeasible path",
                                 ISA::ErrorCode::UNR);
      continue;
    }
    if (!evaluateResidual(current.dyn->residual, assignments[a], memo)) {
      fail(loc, "a split did not determine the value it splits on");
      return {};
    }
    for (Path &r : runPath(std::move(q), armStop, armDepth))
      arrived.push_back(std::move(r));
  }
  splitting.erase(current.dyn->residual);
  if (failed)
    return {};
  return continueMerged(std::move(arrived), stop, depth);
}

/// Merges paths that meet. Copies that cannot merge, because live values
/// have different widths, run in lockstep one operation of their frame at a
/// time and merge as soon as they can, before the result runs to `stop`.
SmallVector<Path> Specializer::continueMerged(SmallVector<Path> arrived,
                                              Operation *stop, size_t depth) {
  SmallVector<Path> pending = mergePaths(std::move(arrived));
  while (!failed && pending.size() > 1) {
    size_t d = pending.front().frames.size();
    Operation *at = &*pending.front().frames.back()->ip;
    bool together = llvm::all_of(pending, [&](const Path &q) {
      return q.frames.size() == d && &*q.frames.back()->ip == at;
    });
    if (!together || d < depth || (d == depth && at == stop))
      break;
    Operation *next = at->getNextNode();
    bool inLoop = false;
    if (!next || at->hasTrait<OpTrait::IsTerminator>()) {
      // Copies at a branch on an argument of its own block, which merging
      // keeps apart, run to the postdominator of the block or to the join of
      // the iteration, where they may merge. Other copies run to the end of
      // the frame, where fewer values are live.
      next = nullptr;
      if (auto br = dyn_cast<cf::CondBranchOp>(at))
        if (auto arg = dyn_cast<BlockArgument>(br.getCondition()))
          if (arg.getOwner() == br->getBlock()) {
            if (Block *after = postDominator(
                    pending.front().frames.back()->func, at->getBlock()))
              next = &after->front();
            else if (Block *join = iterationJoin(at->getBlock());
                     join && &join->front() != at) {
              next = &join->front();
              inLoop = true;
            }
          }
      if (!next && d == depth && stop)
        break;
    }
    // The branch stays active during the later iterations of the loop, so
    // that they nest within it.
    if (inLoop)
      activeBranches.push_back({d, at});
    SmallVector<Path> moved;
    for (Path &q : pending)
      for (Path &r : runPath(std::move(q), next, d))
        moved.push_back(std::move(r));
    if (inLoop) {
      if (!failed)
        moved =
            continueMerged(std::move(moved), d == depth ? stop : nullptr, d);
      activeBranches.pop_back();
    }
    if (failed)
      return {};
    if (moved.empty())
      return {};
    pending = mergePaths(std::move(moved));
  }
  SmallVector<Path> done;
  for (Path &q : pending)
    for (Path &r : runPath(std::move(q), stop, depth))
      done.push_back(std::move(r));
  return done;
}

/// Returns the next operation of a frame, or null when the frame waits for
/// an invoke, whose continuation is a successor.
Operation *Specializer::positionOf(Frame &frame) {
  if (frame.pending && isa<ISA::InvokeOp>(frame.pending))
    return nullptr;
  return &*frame.ip;
}

/// Returns whether a value of the current function is used at or after an
/// operation. Every value is live at an unknown position.
bool Specializer::isLive(Value v, Operation *at) {
  if (!at)
    return true;
  Block *block = at->getBlock();
  auto func = at->getParentOfType<func::FuncOp>();
  std::unique_ptr<Liveness> &info = liveness[func];
  if (!info)
    info = std::make_unique<Liveness>(func);
  if (const LivenessBlockInfo *blockInfo = info->getLiveness(block))
    if (blockInfo->isLiveOut(v))
      return true;
  for (Operation *o = at; o; o = o->getNextNode())
    if (llvm::is_contained(o->getOperands(), v))
      return true;
  return false;
}

//===----------------------------------------------------------------------===//
// Merging
//===----------------------------------------------------------------------===//

bool Specializer::compatible(const PValue &a, const PValue &b, Type type) {
  if (same(a, b) || a.isUnspecified() || b.isUnspecified())
    return true;
  if (llvm::isa<ap::RealType>(type))
    return realsCompatible(a, b);
  if (isWhole(a) || isWhole(b)) {
    Type ta = typeOf(a, type), tb = typeOf(b, type);
    return ta && ta == tb;
  }
  std::optional<SmallVector<PValue>> ea = elementsOf(a, type);
  std::optional<SmallVector<PValue>> eb = elementsOf(b, type);
  if (ea || eb) {
    if (!ea || !eb || ea->size() != eb->size())
      return false;
    for (size_t i = 0; i < ea->size(); ++i) {
      Type element;
      if (auto structType = llvm::dyn_cast<hw::StructType>(type))
        element = structType.getElements()[i].type;
      else if (auto array = llvm::dyn_cast<ISA::ArrayType>(type))
        element = array.getElementType();
      if (!compatible((*ea)[i], (*eb)[i], element))
        return false;
    }
    return true;
  }
  if (a.kind == PValue::Kind::Exception || b.kind == PValue::Kind::Exception ||
      a.kind == PValue::Kind::Global || b.kind == PValue::Kind::Global)
    return false;
  if (llvm::isa<ap::BitsType>(type)) {
    Type ta = typeOf(a, type), tb = typeOf(b, type);
    return ta && ta == tb;
  }
  return llvm::isa<ap::IntType, ISA::EnumType>(type) || type.isInteger(1);
}

/// Returns whether a runtime value is unspecified or has an unspecified
/// element.
static bool hasUnspecified(const RuntimeValue &v) {
  if (v.isUnspecified())
    return true;
  return v.getKind() == RuntimeValue::Kind::Aggregate &&
         llvm::any_of(v.getElements(),
                      [](const RuntimeValue &e) { return hasUnspecified(e); });
}

/// Returns whether a value is unspecified or has an unspecified element. An
/// unspecified value is static, so only static values and the elements of
/// aggregates are searched.
static bool hasUnspecified(const PValue &v) {
  if (v.isStatic())
    return hasUnspecified(v.value);
  return v.kind == PValue::Kind::Aggregate &&
         llvm::any_of(*v.elements,
                      [](const PValue &e) { return hasUnspecified(e); });
}

unsigned Specializer::orderOf(Value v) {
  if (positions.empty())
    module.walk([&](Operation *op) {
      for (Region &region : op->getRegions())
        for (Block &block : region)
          for (BlockArgument arg : block.getArguments())
            positions.try_emplace(arg, positions.size());
      for (Value result : op->getResults())
        positions.try_emplace(result, positions.size());
    });
  return positions.lookup(v);
}

/// Returns whether a value depends on a fixed choice, or holds one that does.
static bool holdsFixed(const PValue &v) {
  return v.fixed || (v.kind == PValue::Kind::Aggregate &&
                     llvm::any_of(*v.elements, holdsFixed));
}

/// Returns whether exactly one of two values depends on a fixed choice, at any
/// position of an aggregate.
static bool mixesFixed(const PValue &a, const PValue &b) {
  if (a.kind == PValue::Kind::Aggregate && b.kind == PValue::Kind::Aggregate &&
      a.elements->size() == b.elements->size())
    return llvm::any_of(llvm::zip(*a.elements, *b.elements), [](auto pair) {
      return mixesFixed(std::get<0>(pair), std::get<1>(pair));
    });
  return holdsFixed(a) != holdsFixed(b);
}

SmallVector<Path> Specializer::mergePaths(SmallVector<Path> paths) {
  using Key = std::pair<size_t, Operation *>;
  llvm::MapVector<Key, SmallVector<size_t>> groups;
  for (size_t i = 0; i < paths.size(); ++i)
    groups[{paths[i].frames.size(), &*paths[i].frames.back()->ip}].push_back(i);
  SmallVector<Path> result;
  for (auto &[key, members] : groups) {
    // Copies that meet at a conditional branch on an argument of its own
    // block stay apart when they hold different conditions, so that each
    // branches on its own condition, which is static or one a refinement
    // reaches, rather than on a merge of them.
    Value threaded;
    if (auto br = dyn_cast<cf::CondBranchOp>(key.second))
      if (auto arg = dyn_cast<BlockArgument>(br.getCondition()))
        if (arg.getOwner() == br->getBlock())
          threaded = arg;
    // Compatibility is not transitive, since an unspecified value is
    // compatible with values of any width. A copy that is compatible with the
    // first member of a cluster is also compared with the other members on
    // the values that the first member leaves unspecified.
    struct Cluster {
      SmallVector<Path *> members;
      SmallVector<std::pair<size_t, Value>> loose;
      SmallVector<StringAttr> looseGlobals;
      bool scanned = false;
    };
    SmallVector<Cluster> clusters;
    auto fitsFirst = [&](Path &a, Path &b) {
      if (threaded) {
        auto &xa = a.frames.back()->values, &xb = b.frames.back()->values;
        auto x = xa.find(threaded), y = xb.find(threaded);
        if (x == xa.end() || y == xb.end() || !same(x->second, y->second))
          return false;
      }
      bool mixed = false;
      for (size_t level = 0; level < a.frames.size(); ++level) {
        Frame &fa = *a.frames[level], &fb = *b.frames[level];
        if (&fa == &fb)
          continue;
        Operation *position = positionOf(fa);
        for (auto &[v, pv] : fa.values) {
          auto it = fb.values.find(v);
          if (it == fb.values.end())
            continue;
          if (!compatible(pv, it->second, v.getType()) && isLive(v, position))
            return false;
          mixed |= !mixed && mixesFixed(pv, it->second) && isLive(v, position);
        }
      }
      // The integer that a copy takes for an ARBITRARY one would keep the
      // integers of the other copies from being used after a merge. The bound
      // keeps the copies of several such values from multiplying.
      if (mixed && clusters.size() < 8)
        return false;
      for (auto &[name, value] : b.globals) {
        auto global = module.lookupSymbol<var::GlobalOp>(name);
        if (!compatible(value, readGlobal(a, name), global.getType()))
          return false;
      }
      return true;
    };
    auto scan = [&](Cluster &c) {
      Path &first = *c.members.front();
      for (size_t level = 0; level < first.frames.size(); ++level)
        for (auto &[v, pv] : first.frames[level]->values)
          if (hasUnspecified(pv))
            c.loose.push_back({level, v});
      for (auto &[name, value] : first.globals)
        if (hasUnspecified(value))
          c.looseGlobals.push_back(name);
      c.scanned = true;
    };
    auto fitsLoose = [&](Cluster &c, Path &a, Path &b) {
      for (auto [level, v] : c.loose) {
        Frame &fa = *a.frames[level], &fb = *b.frames[level];
        if (&fa == &fb)
          continue;
        auto x = fa.values.find(v), y = fb.values.find(v);
        if (x != fa.values.end() && y != fb.values.end() &&
            !compatible(x->second, y->second, v.getType()) &&
            isLive(v, positionOf(fa)))
          return false;
      }
      for (StringAttr name : c.looseGlobals) {
        auto global = module.lookupSymbol<var::GlobalOp>(name);
        if (!compatible(readGlobal(a, name), readGlobal(b, name),
                        global.getType()))
          return false;
      }
      return true;
    };
    for (size_t i : members) {
      Path &q = paths[i];
      auto cluster = llvm::find_if(clusters, [&](Cluster &c) {
        if (!fitsFirst(*c.members.front(), q))
          return false;
        if (c.members.size() > 1 && !c.scanned)
          scan(c);
        return llvm::all_of(llvm::drop_begin(c.members), [&](Path *member) {
          return fitsLoose(c, *member, q);
        });
      });
      if (cluster == clusters.end())
        cluster = &clusters.emplace_back();
      cluster->members.push_back(&q);
    }
    if (clusters.size() > 128) {
      fail(key.second->getLoc(),
           "too many copies of a continuation with different widths");
      return {};
    }
    for (Cluster &cluster : clusters) {
      if (cluster.members.size() == 1) {
        result.push_back(*cluster.members.front());
        continue;
      }
      std::optional<Path> merged =
          mergeCluster(cluster.members, key.second->getLoc());
      if (!merged)
        return {};
      result.push_back(std::move(*merged));
    }
  }
  return result;
}

std::optional<Path> Specializer::mergeCluster(ArrayRef<Path *> paths,
                                              Location loc) {
  Block *join = new Block();
  function.getBody().push_back(join);
  std::vector<SmallVector<Value>> incoming(paths.size());
  Path result = *paths.front();
  // The merged path keeps the conditions that every copy assumed before the
  // copies diverged.
  size_t common = result.facts.size();
  for (Path *q : paths.drop_front()) {
    size_t k = 0;
    while (k < common && k < q->facts.size() && q->facts[k] == result.facts[k])
      ++k;
    common = k;
  }
  result.facts.resize(common);
  // An input stays narrowed where every copy narrowed it, to the labels that
  // any copy allows.
  result.narrowed.clear();
  for (auto &narrowing : paths.front()->narrowed) {
    unsigned input = narrowing.first;
    const PValue &first = narrowing.second;
    SmallVector<PValue> vals;
    for (Path *q : paths) {
      auto it = q->narrowed.find(input);
      if (it == q->narrowed.end())
        break;
      vals.push_back(it->second);
    }
    if (vals.size() != paths.size())
      continue;
    if (llvm::all_of(vals, [&](const PValue &v) { return same(v, first); })) {
      result.narrowed[input] = first;
      continue;
    }
    std::optional<SmallVector<unsigned>> labels =
        labelsOf(vals, inputs[input].type);
    if (labels && inputs[input].argument)
      result.narrowed[input] =
          PValue::dynamic(Dyn{inputs[input].argument, {}, {}, labels});
  }
  // Splits substitute values in every frame, so any frame may differ.
  for (size_t level = 0; level < result.frames.size(); ++level) {
    if (llvm::all_of(paths, [&](Path *q) {
          return q->frames[level] == paths.front()->frames[level];
        }))
      continue;
    result.frames[level] =
        std::make_shared<Frame>(*paths.front()->frames[level]);
    Frame &frame = *result.frames[level];
    SmallVector<Value> keys;
    for (auto &[v, pv] : paths.front()->frames[level]->values)
      keys.push_back(v);
    llvm::sort(keys, [&](Value a, Value b) { return orderOf(a) < orderOf(b); });
    Operation *position = positionOf(*paths.front()->frames[level]);
    for (Value key : keys) {
      if (!isLive(key, position)) {
        frame.values.erase(key);
        continue;
      }
      SmallVector<PValue> vals;
      bool everywhere = true;
      for (Path *q : paths) {
        auto it = q->frames[level]->values.find(key);
        if (it == q->frames[level]->values.end()) {
          everywhere = false;
          break;
        }
        vals.push_back(it->second);
      }
      if (!everywhere) {
        frame.values.erase(key);
        continue;
      }
      std::optional<PValue> merged =
          mergeValues(paths, vals, key.getType(), join, incoming, loc);
      if (!merged)
        return std::nullopt;
      frame.values[key] = *merged;
    }
  }
  llvm::SetVector<StringAttr> names;
  for (Path *q : paths)
    for (auto &[name, value] : q->globals)
      names.insert(name);
  for (StringAttr name : names) {
    SmallVector<PValue> vals;
    for (Path *q : paths)
      vals.push_back(readGlobal(*q, name));
    auto global = module.lookupSymbol<var::GlobalOp>(name);
    std::optional<PValue> merged =
        mergeValues(paths, vals, global.getType(), join, incoming, loc);
    if (!merged)
      return std::nullopt;
    result.globals[name] = *merged;
  }
  for (auto [q, args] : llvm::zip(paths, incoming)) {
    OpBuilder b = at(*q);
    cf::BranchOp::create(b, loc, join, args);
  }
  result.insert = join;
  return result;
}

/// Returns whether the residuals of a dynamic value are defined on the
/// chain of single predecessors above the insertion block of every path, so
/// that they dominate a join of the paths.
static bool definedOnEveryPath(const Dyn &d, ArrayRef<Path *> paths) {
  SmallVector<Value> residuals;
  if (d.residual)
    residuals.push_back(d.residual);
  for (const Segment &s : d.segments)
    if (s.residual)
      residuals.push_back(s.residual);
  for (Value r : residuals) {
    Block *home = r.getParentBlock();
    for (Path *p : paths) {
      Block *b = p->insert;
      while (b && b != home)
        b = b->getSinglePredecessor();
      if (!b)
        return false;
    }
  }
  return true;
}

/// Returns the labels that merged values of an enumeration may hold, or
/// nothing when one of them may hold any label. An unspecified value may
/// hold any of the labels of the others, and an unread input the labels the
/// configuration allows for it.
std::optional<SmallVector<unsigned>>
Specializer::labelsOf(ArrayRef<PValue> vals, Type type) {
  if (!llvm::isa<ISA::EnumType>(type))
    return std::nullopt;
  SmallVector<unsigned> labels;
  for (const PValue &v : vals) {
    if (v.isUnspecified())
      continue;
    if (v.isStatic() && v.value.getKind() == RuntimeValue::Kind::Label)
      labels.push_back(v.value.getLabel());
    else if (v.kind == PValue::Kind::Dynamic && v.dyn->labels)
      labels.append(v.dyn->labels->begin(), v.dyn->labels->end());
    else if (v.kind == PValue::Kind::Unread && inputs[v.input].labels)
      labels.append(inputs[v.input].labels->begin(),
                    inputs[v.input].labels->end());
    else
      return std::nullopt;
  }
  llvm::sort(labels);
  labels.erase(llvm::unique(labels), labels.end());
  return labels;
}

/// Merges the values of the copies, which depends on a fixed choice when one
/// of them does.
std::optional<PValue> Specializer::mergeValues(
    ArrayRef<Path *> paths, ArrayRef<PValue> vals, Type type, Block *join,
    std::vector<SmallVector<Value>> &incoming, Location loc) {
  std::optional<PValue> merged =
      mergeValuesOf(paths, vals, type, join, incoming, loc);
  if (merged)
    merged->fixed |=
        llvm::any_of(vals, [](const PValue &v) { return v.fixed; });
  return merged;
}

std::optional<PValue> Specializer::mergeValuesOf(
    ArrayRef<Path *> paths, ArrayRef<PValue> vals, Type type, Block *join,
    std::vector<SmallVector<Value>> &incoming, Location loc) {
  SmallVector<PValue> known;
  for (const PValue &v : vals)
    if (!v.isUnspecified())
      known.push_back(v);
  if (known.empty())
    return vals.front();
  // A value with residuals that only some copies hold may be defined on
  // their paths alone, so it reaches the join through block arguments,
  // unless its residuals are defined on every path. Inputs and statics are
  // defined everywhere.
  bool everyKnown = known.size() == vals.size();
  bool local = known[0].kind == PValue::Kind::Aggregate ||
               known[0].kind == PValue::Kind::Exception ||
               known[0].kind == PValue::Kind::Real ||
               (known[0].kind == PValue::Kind::Dynamic &&
                !definedOnEveryPath(*known[0].dyn, paths));
  if ((everyKnown || !local) &&
      llvm::all_of(known, [&](const PValue &v) { return same(v, known[0]); })) {
    PValue result = known[0];
    if (llvm::any_of(
            vals, [&](const PValue &v) { return v.origin != result.origin; }))
      result.origin = nullptr;
    return result;
  }
  if (llvm::isa<ap::RealType>(type))
    return mergeReals(paths, vals, join, incoming, loc);
  SmallVector<SmallVector<PValue>> elements;
  bool structured = true;
  // An unspecified aggregate merges as elements that are all unspecified,
  // as many as the other aggregates have.
  std::optional<size_t> width;
  for (const PValue &v : known)
    if (std::optional<SmallVector<PValue>> e = elementsOf(v, type)) {
      width = e->size();
      break;
    }
  for (const PValue &v : vals) {
    std::optional<SmallVector<PValue>> e = elementsOf(v, type);
    if (!e && v.isUnspecified() && width)
      e = SmallVector<PValue>(*width, v);
    if (!e) {
      structured = false;
      break;
    }
    elements.push_back(std::move(*e));
  }
  if (structured) {
    size_t count = elements.front().size();
    if (llvm::any_of(elements, [&](const SmallVector<PValue> &e) {
          return e.size() != count;
        })) {
      fail(loc, "merge of arrays of different lengths");
      return std::nullopt;
    }
    std::vector<PValue> merged;
    for (size_t i = 0; i < count; ++i) {
      Type element;
      if (auto structType = llvm::dyn_cast<hw::StructType>(type))
        element = structType.getElements()[i].type;
      else if (auto array = llvm::dyn_cast<ISA::ArrayType>(type))
        element = array.getElementType();
      SmallVector<PValue> column;
      for (auto &e : elements) {
        if (e.size() != count) {
          fail(loc, "merge of arrays of different lengths");
          return std::nullopt;
        }
        column.push_back(e[i]);
      }
      std::optional<PValue> m =
          mergeValues(paths, column, element, join, incoming, loc);
      if (!m)
        return std::nullopt;
      merged.push_back(*m);
    }
    return PValue::aggregate(std::move(merged));
  }
  if (llvm::any_of(vals, [](const PValue &v) {
        return v.kind == PValue::Kind::Exception;
      })) {
    StringAttr name;
    SmallVector<PValue> payloads;
    // An unspecified copy holds an exception of the same type with an
    // unspecified payload.
    for (const PValue &v : vals) {
      if (v.isUnspecified()) {
        payloads.push_back(v);
        continue;
      }
      StringAttr t = v.kind == PValue::Kind::Exception
                         ? v.name
                         : v.value.getExceptionType();
      if (name && t != name) {
        fail(loc, "merge of exceptions of different types");
        return std::nullopt;
      }
      name = t;
      payloads.push_back(v.kind == PValue::Kind::Exception
                             ? *v.payload
                             : PValue::of(v.value.getPayload()));
    }
    auto decl = module.lookupSymbol<ISA::ExceptionTypeOp>(name);
    std::optional<PValue> payload =
        mergeValues(paths, payloads, decl.getPayload(), join, incoming, loc);
    if (!payload)
      return std::nullopt;
    return PValue::exception(name, *payload);
  }
  // Values that all equal one residual value merge into it. A static value
  // equals it when its path holds the same static value with that origin.
  auto residualOf = [](const PValue &v) -> Value {
    if (v.isStatic())
      return v.origin;
    if (v.kind == PValue::Kind::Dynamic && v.dyn->segments.empty())
      return v.dyn->residual;
    if (v.kind == PValue::Kind::Dynamic && v.dyn->segments.size() == 1 &&
        !v.dyn->segments.front().constant && v.dyn->segments.front().low == 0 &&
        v.dyn->segments.front().width ==
            v.dyn->segments.front().residual.getType().getIntOrFloatBitWidth())
      return v.dyn->segments.front().residual;
    return {};
  };
  Value common;
  for (const PValue &v : known)
    if ((common = residualOf(v)))
      break;
  bool shared = static_cast<bool>(common);
  for (size_t i = 0; shared && i < vals.size(); ++i) {
    const PValue &v = vals[i];
    Value r = residualOf(v);
    if (!r && v.isStatic() && !v.value.isUnspecified()) {
      for (auto &frame : llvm::reverse(paths[i]->frames)) {
        for (auto &[key, other] : frame->values)
          if (other.isStatic() && other.origin == common &&
              equal(other.value, v.value)) {
            r = common;
            break;
          }
        if (r)
          break;
      }
    }
    if (r != common)
      shared = false;
  }
  if (shared && known.size() == vals.size()) {
    if (llvm::isa<ap::IntType>(type)) {
      std::optional<Interval> range;
      for (const PValue &v : known)
        if (std::optional<Interval> r = rangeOf(v))
          range = range ? hull(*range, *r) : *r;
      if (range)
        return intValue(common, *range);
    } else if (llvm::isa<ap::BitsType>(type)) {
      return bitsOf(*paths.front(), common);
    } else {
      return PValue::dynamic(Dyn{common, {}, {}, labelsOf(vals, type)});
    }
  }
  Type target;
  std::optional<Interval> range;
  if (llvm::isa<ap::IntType>(type)) {
    for (const PValue &v : known) {
      std::optional<Interval> r = rangeOf(v);
      if (!r) {
        fail(loc, "merge of an integer without a bounded range");
        return std::nullopt;
      }
      range = range ? hull(*range, *r) : *r;
    }
    target = builder.getIntegerType(widthOf(*range));
  } else {
    for (const PValue &v : known) {
      Type t = typeOf(v, type);
      if (!t || (target && t != target)) {
        fail(loc, "merge of values of different types");
        return std::nullopt;
      }
      target = t;
    }
  }
  BlockArgument arg = join->addArgument(target, loc);
  for (size_t i = 0; i < paths.size(); ++i) {
    Value v = materialize(*paths[i], vals[i], type, target, loc);
    if (!v)
      return std::nullopt;
    incoming[i].push_back(v);
  }
  if (range)
    return intValue(arg, *range);
  if (llvm::isa<ap::BitsType>(type))
    return mergedBits(paths, vals, arg, loc);
  return PValue::dynamic(Dyn{arg, {}, {}, labelsOf(vals, type)});
}

/// Returns the bitvector that merged values reach a join with, as the block
/// argument that holds them, except for the bits that every value holds as
/// the same constant, which stay constant. An unspecified value may hold any
/// bits, so it does not decide which bits are constant.
PValue Specializer::mergedBits(ArrayRef<Path *> paths, ArrayRef<PValue> vals,
                               Value arg, Location loc) {
  unsigned width = arg.getType().getIntOrFloatBitWidth();
  std::optional<APInt> value;
  APInt mask = APInt::getAllOnes(width);
  for (auto [path, v] : llvm::zip(paths, vals)) {
    if (v.isUnspecified())
      continue;
    APInt bits(width, 0), known(width, 0);
    unsigned at = 0;
    if (std::optional<SmallVector<Segment>> segments =
            segmentsOf(*path, v, loc)) {
      for (const Segment &segment : *segments) {
        if (segment.constant && at + segment.width <= width) {
          known.setBits(at, at + segment.width);
          bits.insertBits(*segment.constant, at);
        }
        at += segment.width;
      }
    }
    if (at != width)
      return bitsOf(*path, arg);
    mask &= value ? known & ~(*value ^ bits) : known;
    value = bits;
  }
  if (!value || mask.isZero())
    return bitsOf(*paths.front(), arg);
  SmallVector<Segment> segments;
  for (unsigned low = 0; low < width;) {
    bool constant = mask[low];
    unsigned high = low;
    while (high < width && mask[high] == constant)
      ++high;
    Segment s;
    s.width = high - low;
    if (constant) {
      s.constant = value->extractBits(s.width, low);
    } else {
      s.residual = arg;
      s.low = low;
    }
    segments.push_back(s);
    low = high;
  }
  PValue merged = bitsValue(std::move(segments));
  if (merged.kind != PValue::Kind::Dynamic)
    return merged;
  // The block argument holds the constant bits too, so it stands for the
  // whole value where the value is materialized, unless a copy is unspecified
  // without being poison, which reaches the argument as zero.
  if (llvm::any_of(vals, [](const PValue &v) {
        return v.isUnspecified() && !v.value.isPoison();
      }))
    return merged;
  Dyn d = *merged.dyn;
  d.whole = arg;
  return PValue::dynamic(std::move(d));
}

//===----------------------------------------------------------------------===//
// State
//===----------------------------------------------------------------------===//

std::optional<BitPattern> Specializer::patternOf(const InputInfo &info) {
  for (const PartialPin &pin : partialPins)
    if (pin.where.global == info.global && pin.where.path == info.path &&
        info.initial.getKind() == RuntimeValue::Kind::Bits)
      return pin.pattern;
  return std::nullopt;
}

std::optional<SmallVector<unsigned>>
Specializer::pinnedLabels(const InputInfo &info) {
  for (const LabelPin &pin : labelPins)
    if (pin.where.global == info.global && pin.where.path == info.path)
      return pin.labels;
  return std::nullopt;
}

unsigned Specializer::rootInput(StringAttr global) {
  auto it = rootInputs.find(global);
  if (it != rootInputs.end())
    return it->second;
  auto op = module.lookupSymbol<var::GlobalOp>(global);
  InputInfo info;
  info.global = global;
  info.type = op.getType();
  if (Cell *cell = machine.getGlobal(global)) {
    info.initial = cell->value;
    for (auto &[path, range] : cell->ranges)
      if (path.empty() && info.initial.getKind() == RuntimeValue::Kind::Int)
        info.range = Interval{range.first, range.second};
  }
  info.pattern = patternOf(info);
  info.labels = pinnedLabels(info);
  inputs.push_back(std::move(info));
  rootInputs[global] = inputs.size() - 1;
  return inputs.size() - 1;
}

unsigned Specializer::childInput(unsigned id, unsigned index) {
  auto it = inputs[id].children.find(index);
  if (it != inputs[id].children.end())
    return it->second;
  InputInfo child;
  child.global = inputs[id].global;
  child.path = inputs[id].path;
  child.path.push_back(index);
  child.parent = id;
  if (auto structType = llvm::dyn_cast<hw::StructType>(inputs[id].type))
    child.type = structType.getElements()[index].type;
  else if (auto array = llvm::dyn_cast<ISA::ArrayType>(inputs[id].type))
    child.type = array.getElementType();
  if (inputs[id].initial.getKind() == RuntimeValue::Kind::Aggregate &&
      index < inputs[id].initial.getElements().size())
    child.initial = inputs[id].initial.getElements()[index];
  // An integer of a global that starts ARBITRARY has the range of its type.
  if (child.initial.getKind() == RuntimeValue::Kind::Int)
    if (Cell *cell = machine.getGlobal(child.global))
      for (auto &[path, range] : cell->ranges)
        if (ArrayRef(path) == ArrayRef(child.path))
          child.range = Interval{range.first, range.second};
  child.pattern = patternOf(child);
  child.labels = pinnedLabels(child);
  inputs.push_back(std::move(child));
  inputs[id].children[index] = inputs.size() - 1;
  return inputs.size() - 1;
}

std::optional<SmallVector<PValue>> Specializer::elementsOf(const PValue &v,
                                                           Type type) {
  if (!llvm::isa<hw::StructType, ISA::ArrayType>(type))
    return std::nullopt;
  SmallVector<PValue> result;
  switch (v.kind) {
  case PValue::Kind::Static:
    if (v.value.getKind() != RuntimeValue::Kind::Aggregate)
      return std::nullopt;
    for (const RuntimeValue &e : v.value.getElements())
      result.push_back(PValue::of(e));
    return result;
  case PValue::Kind::Aggregate:
    result.append(v.elements->begin(), v.elements->end());
    return result;
  case PValue::Kind::Unread: {
    const RuntimeValue &initial = inputs[v.input].initial;
    if (initial.getKind() != RuntimeValue::Kind::Aggregate)
      return std::nullopt;
    for (unsigned i = 0, e = initial.getElements().size(); i < e; ++i)
      result.push_back(PValue::unread(childInput(v.input, i)));
    return result;
  }
  default:
    return std::nullopt;
  }
}

PValue Specializer::withLeaf(const PValue &base, ArrayRef<unsigned> path,
                             Type type, const PValue &leaf) {
  if (path.empty())
    return leaf;
  std::optional<SmallVector<PValue>> elements = elementsOf(base, type);
  if (!elements || path.front() >= elements->size())
    return base;
  Type element;
  if (auto structType = llvm::dyn_cast<hw::StructType>(type))
    element = structType.getElements()[path.front()].type;
  else
    element = llvm::cast<ISA::ArrayType>(type).getElementType();
  (*elements)[path.front()] =
      withLeaf((*elements)[path.front()], path.drop_front(), element, leaf);
  return PValue::aggregate(
      std::vector<PValue>(elements->begin(), elements->end()));
}

/// Returns whether a type has a width or a length that it does not state.
static bool hasShape(Type type) {
  if (auto structType = llvm::dyn_cast<hw::StructType>(type))
    return llvm::any_of(structType.getElements(),
                        [](const auto &field) { return hasShape(field.type); });
  return llvm::isa<ap::BitsType, ISA::ArrayType>(type);
}

PValue Specializer::initialGlobal(StringAttr name) {
  auto it = initialGlobals.find(name);
  if (it != initialGlobals.end())
    return it->second;
  auto op = module.lookupSymbol<var::GlobalOp>(name);
  PValue value;
  // The initial value of a mutable global is an input, but its initializer
  // gives the widths and the lengths of its type.
  bool isVar = op.getKind() == var::GlobalKind::var;
  auto undecided = undecidedGlobals.find(name);
  if (undecided != undecidedGlobals.end() && (!isVar || hasShape(op.getType())))
    fail(op.getLoc(), undecided->second);
  if (isVar) {
    value = PValue::unread(rootInput(name));
  } else if (Cell *cell = machine.getGlobal(name)) {
    value = PValue::of(cell->value);
  }
  for (const Pinned &pin : pinned)
    if (pin.where.global == name)
      value =
          withLeaf(value, pin.where.path, op.getType(), PValue::of(pin.value));
  initialGlobals[name] = value;
  return value;
}

PValue Specializer::readGlobal(Path &p, StringAttr name) {
  auto it = p.globals.find(name);
  if (it != p.globals.end())
    return it->second;
  return initialGlobal(name);
}

PValue Specializer::leafValue(Path &p, const StatePath &where) {
  PValue v = readGlobal(p, where.global);
  Type type = module.lookupSymbol<var::GlobalOp>(where.global).getType();
  for (unsigned index : where.path) {
    if (isWhole(v)) {
      auto array = llvm::cast<hw::ArrayType>(v.dyn->residual.getType());
      if (index >= array.getNumElements())
        return PValue::of(RuntimeValue());
      Location loc = p.insert->getParentOp()->getLoc();
      Value i =
          constant(p, APInt(indexWidth(array.getNumElements()), index), loc);
      OpBuilder b = at(p);
      type = llvm::cast<ISA::ArrayType>(type).getElementType();
      v = elementValue(p, hw::ArrayGetOp::create(b, loc, v.dyn->residual, i),
                       type);
      continue;
    }
    std::optional<SmallVector<PValue>> elements = elementsOf(v, type);
    if (!elements || index >= elements->size())
      return PValue::of(RuntimeValue());
    v = (*elements)[index];
    if (auto structType = llvm::dyn_cast<hw::StructType>(type))
      type = structType.getElements()[index].type;
    else
      type = llvm::cast<ISA::ArrayType>(type).getElementType();
  }
  return v;
}

Value Specializer::addArgument(Type type, std::string name,
                               std::optional<Interval> range, Location loc) {
  argNames.push_back(std::move(name));
  argRanges.push_back(range);
  argLabels.push_back(std::nullopt);
  return entry->addArgument(type, loc);
}

/// Returns the isa.input name of an input, a global or an argument of the
/// root.
std::string Specializer::inputName(const InputInfo &info) {
  if (info.parameter)
    return "argument:" + formatArgument(source, {*info.parameter, info.path,
                                                 info.type});
  return "global:" + formatPath(module, {info.global, info.path, info.type});
}

/// Describes an input for an error message.
std::string Specializer::describeInput(const InputInfo &info) {
  if (info.parameter)
    return "the argument " +
           formatArgument(source, {*info.parameter, info.path, info.type});
  return "the global " +
         formatPath(module, {info.global, info.path, info.type});
}

Value Specializer::argument(unsigned id, Location loc) {
  InputInfo &info = inputs[id];
  if (info.argument)
    return info.argument;
  Type target;
  std::optional<Interval> range;
  // A boolean or an enumeration input whose initial value is unspecified
  // takes its type from the global, while a bitvector or an integer needs the
  // width or range of an initial value.
  if (info.initial.isUnspecified()) {
    if (info.type.isInteger(1) || llvm::isa<ISA::EnumType>(info.type)) {
      info.argument = addArgument(
          info.type.isInteger(1) ? Type(builder.getI1Type()) : info.type,
          inputName(info), std::nullopt, loc);
      argLabels.back() = info.labels;
      return info.argument;
    }
    fail(loc, describeInput(info) +
                  " is an input with an unspecified initial value, which the "
                  "configuration must pin");
    return nullptr;
  }
  switch (info.initial.getKind()) {
  case RuntimeValue::Kind::Bits:
    if (info.initial.getBits().getBitWidth() == 0)
      return nullptr;
    target = builder.getIntegerType(info.initial.getBits().getBitWidth());
    break;
  case RuntimeValue::Kind::Bool:
    target = builder.getI1Type();
    break;
  case RuntimeValue::Kind::Label:
    target = info.type;
    break;
  case RuntimeValue::Kind::Int:
    if (!info.range) {
      fail(loc, describeInput(info) +
                    " is an integer input without a bounded range");
      return nullptr;
    }
    range = info.range;
    target = builder.getIntegerType(widthOf(*info.range));
    break;
  default:
    fail(loc, describeInput(info) + " is an input of an unsupported type");
    return nullptr;
  }
  info.argument = addArgument(target, inputName(info), range, loc);
  argLabels.back() = info.labels;
  return info.argument;
}

/// Returns the argument holding a whole array input, or null when the array
/// has fewer than two elements or its elements are not bitvectors of one
/// width or booleans.
Value Specializer::wholeArgument(unsigned id, Location loc) {
  if (inputs[id].argument)
    return inputs[id].argument;
  auto array = llvm::dyn_cast<ISA::ArrayType>(inputs[id].type);
  if (!array || inputs[id].initial.getKind() != RuntimeValue::Kind::Aggregate ||
      !(llvm::isa<ap::BitsType>(array.getElementType()) ||
        array.getElementType().isInteger(1)))
    return nullptr;
  size_t length = inputs[id].initial.getElements().size();
  if (length < 2)
    return nullptr;
  Type element;
  for (size_t i = 0; i < length; ++i) {
    Type t = typeOf(PValue::unread(childInput(id, i)), array.getElementType());
    if (!llvm::isa_and_nonnull<IntegerType>(t) || (element && t != element))
      return nullptr;
    element = t;
  }
  InputInfo &info = inputs[id];
  info.argument = addArgument(
      hw::ArrayType::get(element, length),
      "global:" + formatPath(module, {info.global, info.path, info.type}),
      std::nullopt, loc);
  return info.argument;
}

/// Returns the array input that some of the elements of an array value are
/// unread elements of.
std::optional<unsigned> Specializer::arrayInput(ArrayRef<PValue> elements) {
  for (auto [i, e] : llvm::enumerate(elements))
    if (e.kind == PValue::Kind::Unread && inputs[e.input].parent &&
        inputs[e.input].path.back() == i &&
        llvm::isa<ISA::ArrayType>(inputs[*inputs[e.input].parent].type))
      return inputs[e.input].parent;
  return std::nullopt;
}

/// Returns the residual index of an array of a length from an integer whose
/// range lies within the array.
Value Specializer::arrayIndex(Path &p, const PValue &index, Interval range,
                              uint64_t length, Location loc) {
  unsigned width = widthOf(range), k = indexWidth(length);
  Value i = intAt(p, index, width, loc);
  if (!i || width == k)
    return i;
  OpBuilder b = at(p);
  if (width > k)
    return comb::ExtractOp::create(b, loc, b.getIntegerType(k), i, 0);
  return comb::createZExt(b, loc, i, k);
}

PValue Specializer::elementValue(Path &p, Value residual, Type type) {
  if (llvm::isa<ap::BitsType>(type))
    return bitsOf(p, residual);
  return PValue::dynamic(Dyn{residual, {}, {}});
}

//===----------------------------------------------------------------------===//
// Residual code
//===----------------------------------------------------------------------===//

/// Returns bits of a residual value, sharing the slices of arguments.
Value Specializer::slice(Path &p, Value residual, unsigned low, unsigned width,
                         Location loc) {
  if (low == 0 && width == residual.getType().getIntOrFloatBitWidth())
    return residual;
  auto arg = dyn_cast<BlockArgument>(residual);
  if (!arg || arg.getOwner() != entry) {
    OpBuilder b = at(p);
    return comb::ExtractOp::create(b, loc, b.getIntegerType(width), residual,
                                   low);
  }
  Value &cached = argSlices[{residual, low, width}];
  if (!cached) {
    OpBuilder b = OpBuilder::atBlockBegin(entry);
    cached =
        comb::ExtractOp::create(b, loc, b.getIntegerType(width), residual, low);
  }
  return cached;
}

Value Specializer::constant(Path &p, const APInt &v, Location loc) {
  OpBuilder b = at(p);
  return hw::ConstantOp::create(b, loc, v);
}

PValue Specializer::intValue(Value residual, Interval range) {
  if (isPoint(range))
    return PValue::of(RuntimeValue::integer(range.lo)).from(residual);
  return PValue::dynamic(Dyn{residual, range, {}});
}

/// Returns the integer of a linear form when it is a constant or one of its
/// terms, and otherwise narrows a range to the interval of the form.
std::optional<PValue> Specializer::collapse(const std::optional<Linear> &l,
                                            Interval &range) {
  if (!l)
    return std::nullopt;
  if (l->terms.empty())
    return PValue::of(RuntimeValue::integer(l->constant));
  if (l->terms.size() == 1 &&
      num::compare(l->terms[0].coefficient, num::integer(1)) == 0 &&
      l->constant.isZero())
    return l->terms[0].atom;
  Interval r = linearRange(*l);
  range = {maxOf(range.lo, r.lo), minOf(range.hi, r.hi)};
  if (isPoint(range))
    return PValue::of(RuntimeValue::integer(range.lo));
  return std::nullopt;
}

/// Records the linear form of a dynamic integer, when it is small.
void Specializer::attach(PValue &v, const std::optional<Linear> &l) {
  if (l && v.kind == PValue::Kind::Dynamic && !l->terms.empty() &&
      l->terms.size() <= kMaxLinearTerms)
    v.linear = std::make_shared<const Linear>(*l);
}

PValue Specializer::bitsValue(SmallVector<Segment> segments) {
  SmallVector<Segment> merged;
  for (Segment &s : segments) {
    if (s.width == 0)
      continue;
    if (s.constant && !merged.empty() && merged.back().constant) {
      Segment &last = merged.back();
      last.constant = s.constant->concat(*last.constant);
      last.width += s.width;
      continue;
    }
    if (!s.constant && !merged.empty() && !merged.back().constant &&
        merged.back().residual == s.residual &&
        merged.back().low + merged.back().width == s.low) {
      merged.back().width += s.width;
      continue;
    }
    merged.push_back(s);
  }
  if (merged.empty())
    return PValue::of(RuntimeValue::bits(APInt::getZeroWidth()));
  if (merged.size() == 1 && merged.front().constant)
    return PValue::of(RuntimeValue::bits(*merged.front().constant));
  return PValue::dynamic(Dyn{{}, {}, std::move(merged)});
}

bool Specializer::excludedEquality(ArrayRef<Segment> segments,
                                   ArrayRef<std::optional<bool>> bits) {
  if (exclude.empty() || !llvm::all_of(bits, [](auto b) { return b; }))
    return false;
  // The bits of the encoding that the equality fixes.
  DenseMap<unsigned, bool> fixed;
  unsigned offset = 0;
  for (const Segment &s : segments) {
    if (!s.constant) {
      auto it = encodingRuns.find(s.residual);
      if (it == encodingRuns.end())
        return false;
      for (unsigned i = 0; i < s.width; ++i)
        fixed[it->second + s.low + i] = *bits[offset + i];
    }
    offset += s.width;
  }
  unsigned width = encoding.size();
  return llvm::any_of(exclude, [&](StringRef e) {
    for (unsigned k = 0; k < width; ++k) {
      if (e[k] == 'x')
        continue;
      if (encoding[k] != 'x') {
        if (encoding[k] != e[k])
          return false;
        continue;
      }
      auto it = fixed.find(width - 1 - k);
      if (it == fixed.end() || it->second != (e[k] == '1'))
        return false;
    }
    return true;
  });
}

PValue Specializer::bitsOf(Path &p, Value residual) {
  unsigned width = residual.getType().getIntOrFloatBitWidth();
  Segment s;
  s.width = width;
  s.residual = residual;
  return bitsValue({s});
}

std::optional<SmallVector<Segment>>
Specializer::segmentsOf(Path &p, const PValue &v, Location loc) {
  if (v.isStatic()) {
    if (v.value.getKind() != RuntimeValue::Kind::Bits)
      return std::nullopt;
    Segment s;
    s.width = v.value.getBits().getBitWidth();
    s.constant = v.value.getBits();
    return SmallVector<Segment>{s};
  }
  PValue d = scalar(p, v, ap::BitsType::get(builder.getContext()), loc);
  if (d.kind != PValue::Kind::Dynamic || d.dyn->segments.empty())
    return std::nullopt;
  return d.dyn->segments;
}

std::optional<Interval> Specializer::rangeOf(const PValue &v) {
  if (v.isStatic() && v.value.getKind() == RuntimeValue::Kind::Int)
    return point(v.value.getInt());
  if (v.kind == PValue::Kind::Dynamic && v.dyn->range)
    return v.dyn->range;
  if (v.kind == PValue::Kind::Unread) {
    InputInfo &info = inputs[v.input];
    if (!info.range && info.initial.getKind() == RuntimeValue::Kind::Int)
      info.rangeNeeded = true;
    return info.range;
  }
  return std::nullopt;
}

/// Returns the residual type that a type of the dynamic IR determines on its
/// own, or null when it depends on the value.
static Type fixedResidualType(Type type) {
  if (type.isInteger(1) || llvm::isa<ISA::EnumType>(type))
    return type;
  auto structType = llvm::dyn_cast<hw::StructType>(type);
  if (!structType)
    return {};
  SmallVector<hw::StructType::FieldInfo> fields;
  for (auto field : structType.getElements()) {
    Type t = fixedResidualType(field.type);
    if (!t)
      return {};
    fields.push_back({field.name, t});
  }
  return hw::StructType::get(type.getContext(), fields);
}

Type Specializer::typeOf(const PValue &v, Type type) {
  switch (v.kind) {
  case PValue::Kind::Static:
    // An unspecified value, such as the payload of an inactive constructor,
    // has the residual type of its type when the type determines one.
    if (v.value.isUnspecified() && type)
      return fixedResidualType(type);
    switch (v.value.getKind()) {
    case RuntimeValue::Kind::Int:
      return builder.getIntegerType(widthOf(point(v.value.getInt())));
    case RuntimeValue::Kind::Bits:
      if (v.value.getBits().getBitWidth() == 0)
        return {};
      return builder.getIntegerType(v.value.getBits().getBitWidth());
    case RuntimeValue::Kind::Bool:
      return builder.getI1Type();
    case RuntimeValue::Kind::Label:
      return llvm::dyn_cast<ISA::EnumType>(type);
    default:
      break;
    }
    break;
  case PValue::Kind::Dynamic:
    if (!v.dyn->segments.empty())
      return builder.getIntegerType(bitsWidth(*v.dyn));
    // An integer has the width of its range, which its residual value may
    // be narrower than.
    if (v.dyn->range)
      return builder.getIntegerType(widthOf(*v.dyn->range));
    return v.dyn->residual.getType();
  case PValue::Kind::Unread: {
    const RuntimeValue &initial = inputs[v.input].initial;
    // A boolean or an enumeration input whose initial value is unspecified
    // has the type of the global, as its argument does.
    if (initial.isUnspecified() &&
        (inputs[v.input].type.isInteger(1) ||
         llvm::isa<ISA::EnumType>(inputs[v.input].type)))
      return inputs[v.input].type;
    if (initial.getKind() == RuntimeValue::Kind::Bits &&
        initial.getBits().getBitWidth())
      return builder.getIntegerType(initial.getBits().getBitWidth());
    if (initial.getKind() == RuntimeValue::Kind::Bool)
      return builder.getI1Type();
    if (initial.getKind() == RuntimeValue::Kind::Label)
      return inputs[v.input].type;
    if (initial.getKind() == RuntimeValue::Kind::Int && inputs[v.input].range)
      return builder.getIntegerType(widthOf(*inputs[v.input].range));
    break;
  }
  default:
    break;
  }
  if (std::optional<SmallVector<PValue>> elements = elementsOf(v, type)) {
    if (auto array = llvm::dyn_cast<ISA::ArrayType>(type)) {
      if (!llvm::isa<ap::BitsType>(array.getElementType()) &&
          !array.getElementType().isInteger(1))
        return {};
      Type element;
      for (const PValue &e : *elements) {
        Type t = typeOf(e, array.getElementType());
        if (!llvm::isa_and_nonnull<IntegerType>(t) || (element && t != element))
          return {};
        element = t;
      }
      if (elements->size() < 2)
        return {};
      return hw::ArrayType::get(element, elements->size());
    }
    auto structType = llvm::dyn_cast<hw::StructType>(type);
    if (!structType)
      return {};
    SmallVector<hw::StructType::FieldInfo> fields;
    for (auto [element, field] :
         llvm::zip(*elements, structType.getElements())) {
      Type t = typeOf(element, field.type);
      if (!t)
        return {};
      fields.push_back({field.name, t});
    }
    return hw::StructType::get(builder.getContext(), fields);
  }
  return {};
}

/// Returns whether two bitvectors hold the same constant or the same bit of the
/// same residual value at every position, so that they are always equal.
static bool sameBits(ArrayRef<Segment> a, ArrayRef<Segment> b) {
  auto bitsOf = [](ArrayRef<Segment> segments) {
    SmallVector<std::pair<Value, unsigned>> bits;
    for (const Segment &s : segments)
      for (unsigned i = 0; i < s.width; ++i)
        bits.push_back(s.constant
                           ? std::pair(Value(), unsigned((*s.constant)[i]))
                           : std::pair(s.residual, s.low + i));
    return bits;
  };
  return bitsOf(a) == bitsOf(b);
}

/// Turns an input leaf into a dynamic value.
PValue Specializer::scalar(Path &p, const PValue &v, Type type, Location loc) {
  if (v.kind != PValue::Kind::Unread)
    return v;
  if (auto it = p.narrowed.find(v.input); it != p.narrowed.end())
    return it->second;
  const RuntimeValue &initial = inputs[v.input].initial;
  if (initial.getKind() == RuntimeValue::Kind::Aggregate)
    return v;
  if (initial.getKind() == RuntimeValue::Kind::Int && !inputs[v.input].range) {
    inputs[v.input].rangeNeeded = true;
    return v;
  }
  if (initial.getKind() == RuntimeValue::Kind::Bits &&
      initial.getBits().getBitWidth() == 0)
    return PValue::of(initial);
  Value arg = argument(v.input, loc);
  if (!arg)
    return PValue::of(RuntimeValue());
  switch (initial.getKind()) {
  case RuntimeValue::Kind::Bits: {
    const std::optional<BitPattern> &pattern = inputs[v.input].pattern;
    if (!pattern)
      return bitsOf(p, arg);
    // Runs of pinned bits are constants and the others slices of the input.
    SmallVector<Segment> segments;
    unsigned width = pattern->mask.getBitWidth();
    for (unsigned low = 0; low < width;) {
      bool pinnedBit = pattern->mask[low];
      unsigned high = low;
      while (high < width && pattern->mask[high] == pinnedBit)
        ++high;
      Segment s;
      s.width = high - low;
      if (pinnedBit) {
        s.constant = pattern->value.extractBits(s.width, low);
      } else {
        s.residual = arg;
        s.low = low;
      }
      segments.push_back(s);
      low = high;
    }
    return bitsValue(std::move(segments));
  }
  case RuntimeValue::Kind::Int:
    return intValue(arg, *inputs[v.input].range);
  default:
    return PValue::dynamic(Dyn{arg, {}, {}, inputs[v.input].labels});
  }
}

Value Specializer::materialize(Path &p, const PValue &input, Type type,
                               Type target, Location loc) {
  PValue v = scalar(p, input, type, loc);
  if (failed)
    return nullptr;
  if (v.kind == PValue::Kind::Real) {
    fail(loc, "a dynamic real has no residual form of its own");
    return nullptr;
  }
  fixedUsed |= v.fixed;
  // A static string has no residual form, so it is poison.
  if (v.isStatic() && v.value.getKind() == RuntimeValue::Kind::String)
    v = PValue::of(RuntimeValue::poison());
  if (!target)
    target = typeOf(v, type);
  if (v.isStatic() && v.value.isUnspecified()) {
    if (!target) {
      fail(loc, "unspecified value of unknown type");
      return nullptr;
    }
    OpBuilder b = at(p);
    if (v.value.isPoison())
      return ub::PoisonOp::create(b, loc, target);
    if (auto structType = llvm::dyn_cast<hw::StructType>(target)) {
      SmallVector<Value> fields;
      for (auto field : structType.getElements())
        fields.push_back(
            materialize(p, PValue::of(RuntimeValue()), {}, field.type, loc));
      return hw::StructCreateOp::create(b, loc, structType, fields);
    }
    if (auto enumType = llvm::dyn_cast<ISA::EnumType>(target))
      return ISA::EnumConstantOp::create(
          b, loc, enumType, llvm::cast<StringAttr>(enumType.getLabels()[0]));
    if (llvm::isa<hw::ArrayType>(target))
      return ub::PoisonOp::create(b, loc, target);
    return constant(p, APInt(target.getIntOrFloatBitWidth(), 0), loc);
  }
  if (!target) {
    fail(loc, "value of unknown residual type");
    return nullptr;
  }
  if (auto structType = llvm::dyn_cast<hw::StructType>(target)) {
    std::optional<SmallVector<PValue>> elements = elementsOf(v, type);
    auto source = llvm::dyn_cast<hw::StructType>(type);
    if (!elements || !source) {
      fail(loc, "structure of unknown shape");
      return nullptr;
    }
    SmallVector<Value> fields;
    for (auto [element, field, sourceField] :
         llvm::zip(*elements, structType.getElements(), source.getElements())) {
      Value f = materialize(p, element, sourceField.type, field.type, loc);
      if (!f)
        return nullptr;
      fields.push_back(f);
    }
    OpBuilder b = at(p);
    return hw::StructCreateOp::create(b, loc, structType, fields);
  }
  if (auto arrayTarget = llvm::dyn_cast<hw::ArrayType>(target)) {
    if (isWhole(v)) {
      if (v.dyn->residual.getType() == target)
        return v.dyn->residual;
      fail(loc, "array of a different residual type");
      return nullptr;
    }
    std::optional<SmallVector<PValue>> elements = elementsOf(v, type);
    auto array = llvm::dyn_cast<ISA::ArrayType>(type);
    if (!elements || !array ||
        elements->size() != arrayTarget.getNumElements()) {
      fail(loc, "array of unknown shape");
      return nullptr;
    }
    Type element = arrayTarget.getElementType();
    unsigned k = indexWidth(elements->size());
    // An array whose elements are partly unread elements of an input array
    // updates that input.
    std::optional<unsigned> input = arrayInput(*elements);
    Value base = input ? wholeArgument(*input, loc) : Value();
    if (base && base.getType() == target) {
      for (auto [i, e] : llvm::enumerate(*elements)) {
        if (e.kind == PValue::Kind::Unread && e.input == childInput(*input, i))
          continue;
        Value value = materialize(p, e, array.getElementType(), element, loc);
        if (!value)
          return nullptr;
        OpBuilder b = at(p);
        base = hw::ArrayInjectOp::create(b, loc, base,
                                         constant(p, APInt(k, i), loc), value);
      }
      return base;
    }
    SmallVector<Value> values;
    for (const PValue &e : llvm::reverse(*elements)) {
      Value value = materialize(p, e, array.getElementType(), element, loc);
      if (!value)
        return nullptr;
      values.push_back(value);
    }
    OpBuilder b = at(p);
    return hw::ArrayCreateOp::create(b, loc, values);
  }
  if (auto enumType = llvm::dyn_cast<ISA::EnumType>(target)) {
    if (v.isStatic() && v.value.getKind() == RuntimeValue::Kind::Label) {
      OpBuilder b = at(p);
      return ISA::EnumConstantOp::create(
          b, loc, enumType,
          llvm::cast<StringAttr>(enumType.getLabels()[v.value.getLabel()]));
    }
    if (v.kind == PValue::Kind::Dynamic && v.dyn->residual &&
        v.dyn->residual.getType() == target)
      return v.dyn->residual;
    fail(loc, "enumeration value without a residual form");
    return nullptr;
  }
  unsigned width = target.getIntOrFloatBitWidth();
  if (v.isStatic()) {
    switch (v.value.getKind()) {
    case RuntimeValue::Kind::Int:
      return constant(p, v.value.getInt().sextOrTrunc(width), loc);
    case RuntimeValue::Kind::Bits:
      return constant(p, v.value.getBits().zextOrTrunc(width), loc);
    case RuntimeValue::Kind::Bool:
      return constant(p, APInt(width, v.value.getBool()), loc);
    default:
      fail(loc, "static value without a residual form");
      return nullptr;
    }
  }
  if (v.kind != PValue::Kind::Dynamic) {
    fail(loc, "value without a residual form");
    return nullptr;
  }
  OpBuilder b = at(p);
  if (v.dyn->whole && v.dyn->whole.getType() == target)
    return v.dyn->whole;
  if (!v.dyn->segments.empty()) {
    SmallVector<Value> pieces;
    for (const Segment &s : llvm::reverse(v.dyn->segments)) {
      if (s.constant) {
        pieces.push_back(constant(p, *s.constant, loc));
        continue;
      }
      pieces.push_back(slice(p, s.residual, s.low, s.width, loc));
    }
    if (pieces.size() == 1)
      return pieces.front();
    return comb::ConcatOp::create(b, loc, pieces);
  }
  Value r = v.dyn->residual;
  unsigned have = r.getType().getIntOrFloatBitWidth();
  if (have == width)
    return r;
  if (have < width)
    return comb::createOrFoldSExt(b, loc, r, target);
  return comb::ExtractOp::create(b, loc, target, r, 0);
}

Value Specializer::intAt(Path &p, const PValue &v, unsigned width,
                         Location loc) {
  return materialize(p, v, ap::IntType::get(builder.getContext()),
                     builder.getIntegerType(width), loc);
}

PValue Specializer::select(Path &p, Value condition, const PValue &t,
                           const PValue &f, Type type, Location loc) {
  if (same(t, f) || f.isUnspecified())
    return t;
  if (t.isUnspecified())
    return f;
  if (llvm::isa<ap::RealType>(type))
    return selectReal(p, condition, t, f, loc);
  std::optional<SmallVector<PValue>> et = elementsOf(t, type);
  std::optional<SmallVector<PValue>> ef = elementsOf(f, type);
  if (et && ef && et->size() == ef->size()) {
    std::vector<PValue> elements;
    for (size_t i = 0; i < et->size(); ++i) {
      Type element;
      if (auto structType = llvm::dyn_cast<hw::StructType>(type))
        element = structType.getElements()[i].type;
      else
        element = llvm::cast<ISA::ArrayType>(type).getElementType();
      elements.push_back(
          select(p, condition, (*et)[i], (*ef)[i], element, loc));
    }
    return PValue::aggregate(std::move(elements));
  }
  OpBuilder b = at(p);
  if (llvm::isa<ap::IntType>(type)) {
    std::optional<Interval> rt = rangeOf(t), rf = rangeOf(f);
    if (!rt || !rf) {
      fail(loc, "selection of an integer without a bounded range");
      return PValue::of(RuntimeValue());
    }
    Interval r = hull(*rt, *rf);
    unsigned width = widthOf(r);
    Value vt = intAt(p, t, width, loc), vf = intAt(p, f, width, loc);
    if (!vt || !vf)
      return PValue::of(RuntimeValue());
    return intValue(arith::SelectOp::create(b, loc, condition, vt, vf), r);
  }
  Type target = typeOf(scalar(p, t, type, loc), type);
  Type other = typeOf(scalar(p, f, type, loc), type);
  if (!target || target != other) {
    fail(loc, "selection between values of different types");
    return PValue::of(RuntimeValue());
  }
  Value vt = materialize(p, t, type, target, loc);
  Value vf = materialize(p, f, type, target, loc);
  if (!vt || !vf)
    return PValue::of(RuntimeValue());
  Value r = arith::SelectOp::create(b, loc, condition, vt, vf);
  if (llvm::isa<ap::BitsType>(type))
    return bitsOf(p, r);
  return PValue::dynamic(Dyn{r, {}, {}});
}

/// Returns whether a value is defined before an operation of its function on
/// every path to the operation.
bool Specializer::definedBefore(Value v, Operation *op) {
  if (v.getParentBlock() == op->getBlock())
    return isa<BlockArgument>(v) || v.getDefiningOp()->isBeforeInBlock(op);
  loopOf(op->getBlock());
  return loops[op->getBlock()->getParent()].dominance->properlyDominates(v, op);
}

/// Evaluates a value that an operation after a call computes from static
/// values, without running the operations between. In a loop, the frame holds
/// the value of the previous iteration for an operation after the call, which
/// is evaluated again instead.
std::optional<RuntimeValue>
Specializer::lookahead(Path &p, Value v, Operation *call, unsigned depth) {
  if (depth > 32)
    return std::nullopt;
  if (definedBefore(v, call)) {
    auto &values = p.frames.back()->values;
    auto it = values.find(v);
    if (it != values.end())
      return it->second.isStatic() ? std::optional(it->second.value)
                                   : std::nullopt;
  }
  Operation *def = v.getDefiningOp();
  if (!def || !isMemoryEffectFree(def) || def->getNumResults() != 1)
    return std::nullopt;
  // The arm that the condition of a guarded fact leaves out may depend on the
  // result of the call.
  if (auto select = dyn_cast<arith::SelectOp>(def)) {
    std::optional<RuntimeValue> condition =
        lookahead(p, select.getCondition(), call, depth + 1);
    if (!condition || condition->getKind() != RuntimeValue::Kind::Bool)
      return std::nullopt;
    return lookahead(p,
                     condition->getBool() ? select.getTrueValue()
                                          : select.getFalseValue(),
                     call, depth + 1);
  }
  SmallVector<RuntimeValue> operands, results;
  for (Value operand : def->getOperands()) {
    std::optional<RuntimeValue> r = lookahead(p, operand, call, depth + 1);
    if (!r)
      return std::nullopt;
    operands.push_back(*r);
  }
  if (!machine.evaluate(*def, operands, results))
    return std::nullopt;
  return results.front();
}

/// Returns whether a static result of a call fits the width and the ranges that
/// the facts of its type give it.
bool Specializer::fitsFacts(Path &p, const RuntimeValue &value, Value result,
                            Operation *call) {
  for (Operation *user : result.getUsers()) {
    if (auto assume = dyn_cast<ap::BitsAssumeWidthOp>(user);
        assume && !assume.getAsserted() &&
        value.getKind() == RuntimeValue::Kind::Bits) {
      std::optional<RuntimeValue> width =
          lookahead(p, assume.getWidth(), call, 0);
      if (width && width->getKind() == RuntimeValue::Kind::Int &&
          num::compare(width->getInt(),
                       num::integer(value.getBits().getBitWidth())) != 0)
        return false;
    }
    if (auto assume = dyn_cast<ap::IntAssumeOp>(user);
        assume && !assume.getAsserted() &&
        value.getKind() == RuntimeValue::Kind::Int) {
      SmallVector<APInt> bounds;
      for (Value bound : assume.getBounds()) {
        std::optional<RuntimeValue> b = lookahead(p, bound, call, 0);
        if (!b || b->getKind() != RuntimeValue::Kind::Int)
          break;
        bounds.push_back(b->getInt());
      }
      bool inside =
          bounds.empty() || bounds.size() != assume.getBounds().size();
      for (size_t i = 0; !inside && i + 1 < bounds.size(); i += 2)
        inside = num::compare(bounds[i], value.getInt()) <= 0 &&
                 num::compare(value.getInt(), bounds[i + 1]) <= 0;
      if (!inside)
        return false;
    }
  }
  return true;
}

/// Returns the number of scalars of a residual type.
static size_t scalarsOf(Type type) {
  auto structType = llvm::dyn_cast<hw::StructType>(type);
  if (!structType)
    return 1;
  size_t count = 0;
  for (auto field : structType.getElements())
    count += scalarsOf(field.type);
  return count;
}

/// Returns the residual type of a result of a cut, which the facts the
/// importer attaches to the result determine, or null when they do not, and
/// appends the range of each scalar of the result in order, or nothing for a
/// scalar that is not an integer. Returns null with a split request when a
/// width is dynamic with few values and no fact gives a static type.
Type Specializer::cutResultType(
    Path &p, Value result, Type type, Operation *call,
    SmallVectorImpl<std::optional<Interval>> &ranges) {
  if (type.isInteger(1)) {
    ranges.push_back(std::nullopt);
    return type;
  }
  if (auto structType = llvm::dyn_cast<hw::StructType>(type)) {
    SmallVector<hw::StructType::FieldInfo> fields;
    for (auto [i, field] : llvm::enumerate(structType.getElements())) {
      Type t;
      bool read = false;
      for (Operation *user : result.getUsers())
        if (auto extract = dyn_cast<hw::StructExtractOp>(user))
          if (extract.getFieldIndex() == i) {
            read = true;
            t = cutResultType(p, extract.getResult(), field.type, call, ranges);
            break;
          }
      if (!read && (t = fixedResidualType(field.type)))
        ranges.append(scalarsOf(t), std::nullopt);
      if (!t) {
        if (!failed && !splitRequest)
          fail(call->getLoc(),
               "the field " + field.name.getValue() +
                   " of the result of a cut has no static type");
        return {};
      }
      fields.push_back({field.name, t});
    }
    return hw::StructType::get(builder.getContext(), fields);
  }
  if (llvm::isa<ISA::EnumType>(type)) {
    ranges.push_back(std::nullopt);
    return type;
  }
  std::optional<PValue> dynamicWidth;
  for (Operation *user : result.getUsers()) {
    // An asserted fact does not hold for every result of the cut.
    if (auto assume = dyn_cast<ap::BitsAssumeWidthOp>(user);
        assume && !assume.getAsserted()) {
      std::optional<RuntimeValue> width =
          lookahead(p, assume.getWidth(), call, 0);
      if (!width && !dynamicWidth) {
        auto it = top(p).values.find(assume.getWidth());
        if (it != top(p).values.end() && !it->second.isStatic())
          dynamicWidth = it->second;
      }
      if (width && width->getKind() == RuntimeValue::Kind::Int &&
          !width->getInt().isNegative() && !width->getInt().isZero()) {
        ranges.push_back(std::nullopt);
        return builder.getIntegerType(width->getInt().getZExtValue());
      }
    }
    if (auto assume = dyn_cast<ap::IntAssumeOp>(user);
        assume && !assume.getAsserted()) {
      SmallVector<APInt> bounds;
      for (Value bound : assume.getBounds()) {
        std::optional<RuntimeValue> b = lookahead(p, bound, call, 0);
        if (!b || b->getKind() != RuntimeValue::Kind::Int)
          break;
        bounds.push_back(b->getInt());
      }
      if (bounds.size() == assume.getBounds().size() && !bounds.empty()) {
        ranges.push_back(span(bounds));
        return builder.getIntegerType(widthOf(span(bounds)));
      }
    }
  }
  // A dynamic width of few values is split on, like a cut parameter.
  if (dynamicWidth) {
    if (dynamicWidth->fixed) {
      fail(call->getLoc(), "the width of the result of a cut depends on an "
                           "ARBITRARY integer without a range");
      return {};
    }
    if (std::optional<Interval> r = rangeOf(*dynamicWidth);
        r && fewValues(*dynamicWidth, *r))
      splitRequest = {*dynamicWidth, *r};
  }
  return {};
}

bool Specializer::arbitrary(Path &p, ISA::ArbitraryOp op) {
  SmallVector<RuntimeValue> shape;
  for (auto [i, v] : llvm::enumerate(op.getShape())) {
    PValue s = get(p, v);
    if (s.fixed)
      return fail(op.getLoc(),
                  "the shape of ARBITRARY depends on an ARBITRARY integer "
                  "without a range");
    // A dynamic shape is split on, like a dynamic width.
    if (!s.isStatic())
      return needStatic(
          p, *op, i,
          scalar(p, s, ap::IntType::get(op.getContext()), op.getLoc()),
          "the shape of ARBITRARY");
    shape.push_back(s.value);
  }
  SmallVector<int64_t> ranges;
  if (op.getRanges())
    ranges.append(op.getRanges()->begin(), op.getRanges()->end());
  size_t operand = 0, integer = 0;
  std::optional<PValue> value = arbitraryValue(p, op.getType(), shape, ranges,
                                               operand, integer, op.getLoc());
  if (!value)
    return false;
  set(p, op.getResult(), *value);
  return true;
}

std::optional<PValue>
Specializer::arbitraryValue(Path &p, Type type, ArrayRef<RuntimeValue> shape,
                            ArrayRef<int64_t> ranges, size_t &operand,
                            size_t &integer, Location loc) {
  auto choice = [&](unsigned width) -> Value {
    OpBuilder b = at(p);
    return ISA::ArbitraryOp::create(b, loc, b.getIntegerType(width),
                                    ValueRange{}, DenseI64ArrayAttr());
  };
  if (llvm::isa<ap::BitsType>(type)) {
    uint64_t width = shape[operand++].getInt().getZExtValue();
    if (width == 0)
      return PValue::of(RuntimeValue::bits(APInt::getZeroWidth()));
    return bitsOf(p, choice(width));
  }
  if (type.isInteger(1))
    return PValue::dynamic(Dyn{choice(1), {}, {}});
  if (llvm::isa<ISA::EnumType>(type)) {
    OpBuilder b = at(p);
    Value r = ISA::ArbitraryOp::create(b, loc, type, ValueRange{},
                                       DenseI64ArrayAttr());
    return PValue::dynamic(Dyn{r, {}, {}});
  }
  if (llvm::isa<ap::IntType>(type)) {
    int64_t count = ranges[integer++];
    // An integer without a range has no residual form, and takes zero, the
    // choice of the interpreter without a seed.
    if (count == 0) {
      PValue zero = PValue::of(RuntimeValue::integer(num::integer(0)));
      zero.fixed = true;
      return zero;
    }
    SmallVector<Interval> nonEmpty;
    for (int64_t k = 0; k < count; ++k) {
      const APInt &lo = shape[operand++].getInt();
      const APInt &hi = shape[operand++].getInt();
      if (num::compare(lo, hi) <= 0)
        nonEmpty.push_back({lo, hi});
    }
    if (nonEmpty.size() != 1) {
      fail(loc, "ARBITRARY of an integer type that is not one range");
      return std::nullopt;
    }
    Interval r = nonEmpty.front();
    if (isPoint(r))
      return PValue::of(RuntimeValue::integer(r.lo));
    APInt size = num::add(num::sub(r.hi, r.lo), num::integer(1));
    if (size.isNegative() || !size.isPowerOf2()) {
      fail(loc, "ARBITRARY of an integer range whose size is not a power "
                "of two");
      return std::nullopt;
    }
    unsigned bits = size.logBase2();
    unsigned width = widthOf(r);
    OpBuilder b = at(p);
    Value offset = comb::createZExt(b, loc, choice(bits), width);
    Value low = constant(p, r.lo.sextOrTrunc(width), loc);
    return intValue(comb::AddOp::create(b, loc, low, offset), r);
  }
  if (auto structType = llvm::dyn_cast<hw::StructType>(type)) {
    std::vector<PValue> fields;
    for (auto field : structType.getElements()) {
      std::optional<PValue> f =
          arbitraryValue(p, field.type, shape, ranges, operand, integer, loc);
      if (!f)
        return std::nullopt;
      fields.push_back(*f);
    }
    return PValue::aggregate(std::move(fields));
  }
  if (auto array = llvm::dyn_cast<ISA::ArrayType>(type)) {
    uint64_t length = shape[operand++].getInt().getZExtValue();
    size_t elementOperand = operand, elementInteger = integer;
    std::vector<PValue> elements;
    for (uint64_t i = 0; i < std::max<uint64_t>(length, 1); ++i) {
      operand = elementOperand;
      integer = elementInteger;
      std::optional<PValue> e = arbitraryValue(p, array.getElementType(), shape,
                                               ranges, operand, integer, loc);
      if (!e)
        return std::nullopt;
      if (i < length)
        elements.push_back(*e);
    }
    return PValue::aggregate(std::move(elements));
  }
  fail(loc, "ARBITRARY of an unsupported type");
  return std::nullopt;
}

//===----------------------------------------------------------------------===//
// Residual integers
//===----------------------------------------------------------------------===//

/// Returns the sum or difference of two integers.
PValue Specializer::addInts(Path &p, const PValue &a, const PValue &b,
                            bool subtract, Location loc) {
  if (a.isStatic() && b.isStatic())
    return PValue::of(RuntimeValue::integer(
        subtract ? num::sub(a.value.getInt(), b.value.getInt())
                 : num::add(a.value.getInt(), b.value.getInt())));
  Interval ra = *rangeOf(a), rb = *rangeOf(b);
  Interval r = subtract
                   ? Interval{num::sub(ra.lo, rb.hi), num::sub(ra.hi, rb.lo)}
                   : Interval{num::add(ra.lo, rb.lo), num::add(ra.hi, rb.hi)};
  std::optional<Linear> la = linearOf(a), lb = linearOf(b), l;
  if (la && lb)
    l = combine(*la, *lb, num::integer(subtract ? -1 : 1));
  if (std::optional<PValue> v = collapse(l, r))
    return *v;
  unsigned width = std::max({widthOf(r), widthOf(ra), widthOf(rb)});
  Value x = intAt(p, a, width, loc), y = intAt(p, b, width, loc);
  if (!x || !y)
    return PValue::of(RuntimeValue());
  OpBuilder b2 = at(p);
  Value s = subtract ? comb::SubOp::create(b2, loc, x, y).getResult()
                     : comb::AddOp::create(b2, loc, x, y).getResult();
  PValue v = intValue(s, r);
  attach(v, l);
  return v;
}

/// Returns a boolean as an i1 of the residual code.
Value Specializer::boolAt(Path &p, const PValue &v, Location loc) {
  if (v.isStatic())
    return constant(p, APInt(1, v.value.getBool()), loc);
  return v.dyn->residual;
}

/// Returns the negation of a boolean.
PValue Specializer::notBool(Path &p, const PValue &v, Location loc) {
  if (v.isStatic())
    return PValue::of(RuntimeValue::boolean(!v.value.getBool()));
  OpBuilder b = at(p);
  return PValue::dynamic(
      Dyn{comb::createOrFoldNot(b, loc, v.dyn->residual), {}, {}});
}

/// Returns a magnitude zero-extended to a width.
Value Specializer::zextTo(Path &p, Value v, unsigned width, Location loc) {
  unsigned have = v.getType().getIntOrFloatBitWidth();
  if (have == width)
    return v;
  OpBuilder b = at(p);
  if (have > width)
    return comb::ExtractOp::create(b, loc, b.getIntegerType(width), v, 0);
  return comb::createZExt(b, loc, v, width);
}

/// Returns a non-negative integer as a shift amount of a width, clamped to
/// the width so that a larger amount shifts every bit out.
Value Specializer::shiftAmount(Path &p, const PValue &amount, unsigned width,
                               Location loc) {
  Interval r = *rangeOf(amount);
  APInt limit = num::integer(width);
  if (amount.isStatic()) {
    APInt a = num::min(r.lo, limit);
    return constant(p, a.zextOrTrunc(width), loc);
  }
  unsigned w = std::max(widthOf(r), widthOf({limit, limit}));
  Value a = intAt(p, amount, w, loc);
  OpBuilder b = at(p);
  if (num::compare(r.hi, limit) > 0) {
    Value l = constant(p, limit.sextOrTrunc(w), loc);
    Value over = comb::ICmpOp::create(b, loc, comb::ICmpPredicate::ugt, a, l);
    a = arith::SelectOp::create(b, loc, over, l, a);
  }
  return zextTo(p, a, width, loc);
}

/// Returns the position of the highest or lowest set bit, or the count of
/// set bits, of a bitvector of runs.
PValue Specializer::bitScan(Path &p, ArrayRef<Segment> segments, BitScan kind,
                            Location loc) {
  // The bits from the least significant, each static or an i1 of the
  // residual code. The bits of a run come from one slice of it, which other
  // uses of the run share, so that a split on the result is a split on
  // that slice.
  SmallVector<std::pair<std::optional<bool>, Value>> bits;
  for (const Segment &s : segments) {
    Value run =
        s.constant ? Value() : this->slice(p, s.residual, s.low, s.width, loc);
    for (unsigned i = 0; i < s.width; ++i) {
      if (s.constant) {
        bits.push_back({(*s.constant)[i], Value()});
        continue;
      }
      OpBuilder b = at(p);
      Value bit =
          s.width == 1
              ? run
              : comb::ExtractOp::create(b, loc, b.getIntegerType(1), run, i)
                    .getResult();
      bits.push_back({std::nullopt, bit});
    }
  }
  int64_t n = bits.size();
  OpBuilder bld = at(p);
  if (kind == BitScan::Count) {
    // The count is the number of static ones plus the dynamic bits.
    Interval range{num::integer(0), num::integer(n)};
    unsigned width = widthOf(range);
    int64_t ones = 0, dynamic = 0;
    SmallVector<Value> terms;
    for (auto &[constant, bit] : bits) {
      if (constant) {
        ones += *constant;
        continue;
      }
      ++dynamic;
      terms.push_back(comb::createZExt(bld, loc, bit, width));
    }
    terms.push_back(constant(p, APInt(width, ones), loc));
    Value sum = comb::AddOp::create(bld, loc, ValueRange(terms), false);
    return intValue(sum, {num::integer(ones), num::integer(ones + dynamic)});
  }
  // The position is a chain of selections over the dynamic bits, starting
  // from the nearest static one, which decides every bit past it.
  bool highest = kind == BitScan::Highest;
  int64_t none = highest ? -1 : n;
  unsigned width = widthOf({num::integer(-1), num::integer(n)});
  int64_t start = none;
  for (int64_t k = 0; k < n; ++k) {
    int64_t i = highest ? k : n - 1 - k;
    if (bits[i].first && *bits[i].first)
      start = i;
  }
  int64_t bound = start;
  Value acc = constant(p, APInt(width, start, /*isSigned=*/true), loc);
  for (int64_t k = 0; k < n; ++k) {
    int64_t i = highest ? k : n - 1 - k;
    if ((highest && i <= start) || (!highest && start != none && i >= start))
      continue;
    if (bits[i].first)
      continue;
    bound = i;
    Value position = constant(p, APInt(width, i, /*isSigned=*/true), loc);
    acc = arith::SelectOp::create(bld, loc, bits[i].second, position, acc);
  }
  Interval range = highest ? Interval{num::integer(start), num::integer(bound)}
                           : Interval{num::integer(bound), num::integer(start)};
  return intValue(acc, range);
}

/// Returns the highest set bit of a magnitude, or -1 for zero. A wide
/// magnitude counts its leading zeros by halves: at each step, a magnitude
/// whose top `k` bits are zero moves up by `k` bits.
PValue Specializer::highestBit(Path &p, Value magnitude, Location loc) {
  Segment s;
  s.width = magnitude.getType().getIntOrFloatBitWidth();
  s.residual = magnitude;
  if (auto c = magnitude.getDefiningOp<hw::ConstantOp>()) {
    s.constant = c.getValue();
    s.residual = nullptr;
  }
  if (s.constant || s.width <= 16)
    return bitScan(p, {s}, BitScan::Highest, loc);
  unsigned n = s.width;
  unsigned width = widthOf({num::integer(-1), num::integer(n)});
  OpBuilder b = at(p);
  Value v = magnitude, zeros = constant(p, APInt(width, 0), loc);
  for (unsigned k = llvm::bit_floor(n - 1); k >= 1; k /= 2) {
    Value top = comb::ExtractOp::create(b, loc, b.getIntegerType(k), v, n - k);
    Value none = comb::ICmpOp::create(b, loc, comb::ICmpPredicate::eq, top,
                                      constant(p, APInt(k, 0), loc));
    v = arith::SelectOp::create(
        b, loc, none,
        comb::ShlOp::create(b, loc, v, constant(p, APInt(n, k), loc)), v);
    zeros = arith::SelectOp::create(
        b, loc, none,
        comb::AddOp::create(b, loc, zeros, constant(p, APInt(width, k), loc)),
        zeros);
  }
  Value zero = comb::ICmpOp::create(b, loc, comb::ICmpPredicate::eq, magnitude,
                                    constant(p, APInt(n, 0), loc));
  Value position =
      comb::SubOp::create(b, loc, constant(p, APInt(width, n - 1), loc), zeros);
  Value result = arith::SelectOp::create(
      b, loc, zero, constant(p, APInt::getAllOnes(width), loc), position);
  return intValue(result, {num::integer(-1), num::integer(n - 1)});
}

/// Returns the larger or the smaller of two integers.
PValue Specializer::maxInts(Path &p, const PValue &a, const PValue &b,
                            bool maximum, Location loc) {
  Interval ra = *rangeOf(a), rb = *rangeOf(b);
  if (a.isStatic() && b.isStatic())
    return num::compare(ra.lo, rb.lo) >= 0 == maximum ? a : b;
  Interval r = maximum ? Interval{maxOf(ra.lo, rb.lo), maxOf(ra.hi, rb.hi)}
                       : Interval{minOf(ra.lo, rb.lo), minOf(ra.hi, rb.hi)};
  unsigned width = std::max(widthOf(ra), widthOf(rb));
  Value x = intAt(p, a, width, loc), y = intAt(p, b, width, loc);
  OpBuilder bld = at(p);
  Value greater =
      comb::ICmpOp::create(bld, loc, comb::ICmpPredicate::sgt, x, y);
  Value v = maximum ? arith::SelectOp::create(bld, loc, greater, x, y)
                    : arith::SelectOp::create(bld, loc, greater, y, x);
  return intValue(v, r);
}
//===----------------------------------------------------------------------===//
// Dynamic operations
//===----------------------------------------------------------------------===//

bool Specializer::dynamicOp(Path &p, Operation &op,
                            SmallVector<PValue> &operands) {
  Location loc = op.getLoc();
  MLIRContext *ctx = builder.getContext();
  Type intType = ap::IntType::get(ctx);
  auto result = [&](PValue v) {
    set(p, op.getResult(0), std::move(v));
    return !failed;
  };
  auto unspecified = [&](bool poison = false) {
    for (Value r : op.getResults())
      set(p, r, PValue::of(poison ? RuntimeValue::poison() : RuntimeValue()));
    return true;
  };

  // Booleans decide some results without their other operand.
  if (isa<arith::AndIOp, arith::OrIOp>(op)) {
    bool absorbing = isa<arith::OrIOp>(op);
    for (PValue &v : operands)
      if (v.isStatic() && v.value.isPoison())
        return unspecified(true);
    for (PValue &v : operands)
      if (v.isStatic() && !v.value.isUnspecified() &&
          v.value.getBool() == absorbing)
        return result(PValue::of(RuntimeValue::boolean(absorbing)));
    for (PValue &v : operands)
      if (v.isUnspecified())
        return unspecified();
    for (size_t i = 0; i < 2; ++i)
      if (operands[i].isStatic())
        return result(operands[1 - i]);
    Value a = materialize(p, operands[0], op.getOperand(0).getType(), {}, loc);
    Value b = materialize(p, operands[1], op.getOperand(1).getType(), {}, loc);
    if (!a || !b)
      return false;
    OpBuilder bld = at(p);
    Value r = absorbing ? arith::OrIOp::create(bld, loc, a, b).getResult()
                        : arith::AndIOp::create(bld, loc, a, b).getResult();
    return result(PValue::dynamic(Dyn{r, {}, {}}));
  }
  if (auto sel = dyn_cast<arith::SelectOp>(op)) {
    PValue c = operands[0];
    if (c.isStatic()) {
      if (c.value.isUnspecified())
        return unspecified(c.value.isPoison());
      return result(c.value.getBool() ? operands[1] : operands[2]);
    }
    Value condition = materialize(p, c, sel.getCondition().getType(), {}, loc);
    if (!condition)
      return false;
    return result(
        select(p, condition, operands[1], operands[2], sel.getType(), loc));
  }

  // Structures, arrays, and exceptions keep their structure static.
  if (auto create = dyn_cast<hw::StructCreateOp>(op))
    return result(PValue::aggregate(
        std::vector<PValue>(operands.begin(), operands.end())));
  if (auto extract = dyn_cast<hw::StructExtractOp>(op)) {
    std::optional<SmallVector<PValue>> elements =
        elementsOf(operands[0], extract.getInput().getType());
    if (!elements)
      return operands[0].isUnspecified()
                 ? unspecified()
                 : fail(loc, "field of a structure of unknown shape");
    return result((*elements)[extract.getFieldIndex()]);
  }
  if (auto inject = dyn_cast<hw::StructInjectOp>(op)) {
    std::optional<SmallVector<PValue>> elements =
        elementsOf(operands[0], inject.getInput().getType());
    if (!elements)
      return fail(loc, "update of a structure of unknown shape");
    (*elements)[inject.getFieldIndex()] = operands[1];
    return result(PValue::aggregate(
        std::vector<PValue>(elements->begin(), elements->end())));
  }
  if (auto explode = dyn_cast<hw::StructExplodeOp>(op)) {
    std::optional<SmallVector<PValue>> elements =
        elementsOf(operands[0], explode.getInput().getType());
    if (!elements)
      return fail(loc, "structure of unknown shape");
    for (auto [r, v] : llvm::zip(explode.getResults(), *elements))
      set(p, r, v);
    return true;
  }
  if (auto fill = dyn_cast<ISA::ArrayFillOp>(op)) {
    if (!operands[0].isStatic())
      return needStatic(p, op, 0, scalar(p, operands[0], intType, loc),
                        "the length of an array");
    const APInt &length = operands[0].value.getInt();
    std::optional<uint64_t> n = num::asSmall(length, options.maxLength);
    if (!n)
      return length.isNegative() ? unspecified()
                                 : fail(loc, "array exceeds the length limit");
    return result(PValue::aggregate(std::vector<PValue>(*n, operands[1])));
  }
  if (auto length = dyn_cast<ISA::ArrayLengthOp>(op)) {
    if (isWhole(operands[0]))
      return result(PValue::of(RuntimeValue::integer(APInt(
          64, llvm::cast<hw::ArrayType>(operands[0].dyn->residual.getType())
                  .getNumElements()))));
    std::optional<SmallVector<PValue>> elements =
        elementsOf(operands[0], length.getArray().getType());
    if (!elements)
      return fail(loc, "array of unknown length");
    return result(
        PValue::of(RuntimeValue::integer(APInt(64, elements->size()))));
  }
  if (isa<ISA::ArrayGetOp, ISA::ArraySetOp>(op)) {
    Type arrayType = op.getOperand(0).getType();
    Type elementType = llvm::cast<ISA::ArrayType>(arrayType).getElementType();
    PValue index = operands[1];
    auto set = dyn_cast<ISA::ArraySetOp>(op);
    // A whole array is read and written in the residual code. An array of
    // the state becomes whole at its first access at a dynamic index.
    auto wholeAccess = [&](Value array, Value i) {
      OpBuilder b = at(p);
      if (!set)
        return result(elementValue(p, hw::ArrayGetOp::create(b, loc, array, i),
                                   elementType));
      Type element =
          llvm::cast<hw::ArrayType>(array.getType()).getElementType();
      Value value = materialize(p, operands[2], elementType, element, loc);
      if (!value)
        return false;
      return result(PValue::dynamic(
          Dyn{hw::ArrayInjectOp::create(b, loc, array, i, value), {}, {}}));
    };
    if (isWhole(operands[0])) {
      Value array = operands[0].dyn->residual;
      uint64_t length =
          llvm::cast<hw::ArrayType>(array.getType()).getNumElements();
      Interval bounds{num::integer(0), num::integer(length - 1)};
      std::optional<Interval> r = rangeOf(index);
      if (index.isStatic() && index.value.isUnspecified())
        return unspecified();
      if (!r)
        return fail(loc, "array index without a bounded range");
      if (num::compare(r->lo, bounds.lo) < 0 ||
          num::compare(r->hi, bounds.hi) > 0)
        return fail(loc, "array index that may lie outside the array");
      Value i = arrayIndex(p, index, *r, length, loc);
      if (!i)
        return false;
      return wholeAccess(array, i);
    }
    std::optional<SmallVector<PValue>> elements =
        elementsOf(operands[0], arrayType);
    if (!elements)
      return operands[0].isUnspecified() ? unspecified()
                                         : fail(loc, "array of unknown length");
    if (!index.isStatic() && arrayInput(*elements)) {
      std::optional<Interval> r = rangeOf(index);
      Type target = typeOf(operands[0], arrayType);
      if (r && target && num::compare(r->lo, num::integer(0)) >= 0 &&
          num::compare(r->hi, num::integer(elements->size() - 1)) <= 0) {
        Value array = materialize(p, operands[0], arrayType, target, loc);
        Value i = arrayIndex(p, index, *r, elements->size(), loc);
        if (!array || !i)
          return false;
        return wholeAccess(array, i);
      }
    }
    if (index.isStatic()) {
      if (index.value.isUnspecified())
        return unspecified();
      std::optional<uint64_t> i =
          num::asSmall(index.value.getInt(), elements->size());
      if (!i || *i >= elements->size())
        return unspecified();
      if (!set)
        return result((*elements)[*i]);
      (*elements)[*i] = operands[2];
      return result(PValue::aggregate(
          std::vector<PValue>(elements->begin(), elements->end())));
    }
    std::optional<Interval> r = rangeOf(index);
    if (!r)
      return fail(loc, "array index without a bounded range");
    unsigned width = widthOf(*r);
    Value residual = intAt(p, index, width, loc);
    if (!residual)
      return false;
    SmallVector<uint64_t> candidates;
    for (uint64_t i = 0; i < elements->size(); ++i)
      if (num::compare(r->lo, num::integer(i)) <= 0 &&
          num::compare(num::integer(i), r->hi) <= 0)
        candidates.push_back(i);
    if (candidates.empty())
      return unspecified();
    auto matches = [&](uint64_t i) -> Value {
      OpBuilder b = at(p);
      Value c = constant(p, APInt(width, i), loc);
      return comb::ICmpOp::create(b, loc, comb::ICmpPredicate::eq, residual, c);
    };
    if (!set) {
      PValue acc = (*elements)[candidates.front()];
      for (uint64_t i : ArrayRef(candidates).drop_front())
        acc = select(p, matches(i), (*elements)[i], acc, elementType, loc);
      return result(acc);
    }
    for (uint64_t i : candidates)
      (*elements)[i] =
          select(p, matches(i), operands[2], (*elements)[i], elementType, loc);
    return result(PValue::aggregate(
        std::vector<PValue>(elements->begin(), elements->end())));
  }
  if (isa<ISA::ArrayAssumeLengthOp>(op))
    return result(operands[0]);
  if (auto create = dyn_cast<ISA::ExceptionCreateOp>(op))
    return result(PValue::exception(create.getExceptionTypeAttr().getAttr(),
                                    operands[0]));
  if (auto is = dyn_cast<ISA::ExceptionIsOp>(op)) {
    if (operands[0].kind != PValue::Kind::Exception)
      return fail(loc, "exception of unknown type");
    return result(PValue::of(RuntimeValue::boolean(
        operands[0].name == is.getExceptionTypeAttr().getAttr())));
  }
  if (auto payload = dyn_cast<ISA::ExceptionPayloadOp>(op)) {
    if (operands[0].kind != PValue::Kind::Exception)
      return fail(loc, "exception of unknown type");
    if (operands[0].name != payload.getExceptionTypeAttr().getAttr())
      return unspecified();
    return result(*operands[0].payload);
  }

  // The remaining operations act on scalars.
  for (auto [i, v] : llvm::enumerate(operands))
    v = scalar(p, v, op.getOperand(i).getType(), loc);
  if (failed)
    return false;
  if (!isa<ap::IntAssumeOp>(op)) {
    bool poison = false, any = false;
    for (PValue &v : operands)
      if (v.isUnspecified()) {
        any = true;
        poison |= v.value.isPoison();
      }
    if (any)
      return unspecified(poison);
  }

  if (isa<ap::RealAddOp, ap::RealSubOp, ap::RealMulOp, ap::RealNegOp,
          ap::RealDivOp, ap::RealPowOp, ap::RealCmpOp, ap::RealFromIntOp,
          ap::RealFloorOp, ap::RealCeilOp, ap::RealTruncOp, ap::RealILog2Op>(
          op))
    return realOp(p, op, operands);

  // Integers.
  auto ranges =
      [&](ArrayRef<size_t> which) -> std::optional<SmallVector<Interval>> {
    SmallVector<Interval> result;
    for (size_t i : which) {
      std::optional<Interval> r = rangeOf(operands[i]);
      if (!r) {
        fail(loc, "integer without a bounded range");
        return std::nullopt;
      }
      result.push_back(*r);
    }
    return result;
  };
  auto ring = [&](Interval r, auto build,
                  std::optional<Linear> linear = std::nullopt) {
    if (std::optional<PValue> v = collapse(linear, r))
      return result(*v);
    if (isPoint(r))
      return result(PValue::of(RuntimeValue::integer(r.lo)));
    unsigned width = widthOf(r);
    Value a = intAt(p, operands[0], width, loc);
    Value b = operands.size() > 1 ? intAt(p, operands[1], width, loc) : Value();
    if (!a || (operands.size() > 1 && !b))
      return false;
    OpBuilder bld = at(p);
    PValue v = intValue(build(bld, a, b), r);
    attach(v, linear);
    return result(v);
  };
  if (isa<ap::IntAddOp, ap::IntSubOp, ap::IntMulOp>(op)) {
    auto rs = ranges({0, 1});
    if (!rs)
      return false;
    Interval a = (*rs)[0], b = (*rs)[1], r;
    if (isa<ap::IntAddOp>(op))
      r = {num::add(a.lo, b.lo), num::add(a.hi, b.hi)};
    else if (isa<ap::IntSubOp>(op))
      r = {num::sub(a.lo, b.hi), num::sub(a.hi, b.lo)};
    else
      r = span({num::mul(a.lo, b.lo), num::mul(a.lo, b.hi),
                num::mul(a.hi, b.lo), num::mul(a.hi, b.hi)});
    std::optional<Linear> la = linearOf(operands[0]),
                          lb = linearOf(operands[1]);
    std::optional<Linear> linear;
    if (la && lb) {
      if (isa<ap::IntAddOp>(op))
        linear = combine(*la, *lb, num::integer(1));
      else if (isa<ap::IntSubOp>(op))
        linear = combine(*la, *lb, num::integer(-1));
      else if (operands[1].isStatic())
        linear = combine(Linear{{}, num::integer(0)}, *la,
                         operands[1].value.getInt());
      else if (operands[0].isStatic())
        linear = combine(Linear{{}, num::integer(0)}, *lb,
                         operands[0].value.getInt());
    }
    return ring(
        r,
        [&](OpBuilder &bld, Value x, Value y) -> Value {
          if (isa<ap::IntAddOp>(op))
            return comb::AddOp::create(bld, loc, x, y);
          if (isa<ap::IntSubOp>(op))
            return comb::SubOp::create(bld, loc, x, y);
          return comb::MulOp::create(bld, loc, x, y);
        },
        linear);
  }
  if (isa<ap::IntPowOp>(op)) {
    if (!operands[1].isStatic())
      return needStatic(p, op, 1, operands[1], "the exponent of a power");
    const APInt &exponent = operands[1].value.getInt();
    if (exponent.isNegative())
      return unspecified();
    std::optional<uint64_t> e = num::asSmall(exponent, 64);
    if (!e)
      return fail(loc, "power with a large exponent of a dynamic base");
    auto rs = ranges({0});
    if (!rs)
      return false;
    Interval base = (*rs)[0], r = point(num::integer(1));
    for (uint64_t i = 0; i < *e; ++i)
      r = span({num::mul(r.lo, base.lo), num::mul(r.lo, base.hi),
                num::mul(r.hi, base.lo), num::mul(r.hi, base.hi)});
    if (isPoint(r))
      return result(PValue::of(RuntimeValue::integer(r.lo)));
    unsigned width = widthOf(r);
    Value x = intAt(p, operands[0], width, loc);
    if (!x)
      return false;
    OpBuilder bld = at(p);
    Value acc = hw::ConstantOp::create(bld, loc, APInt(width, 1));
    for (uint64_t i = 0; i < *e; ++i)
      acc = comb::MulOp::create(bld, loc, acc, x);
    return result(intValue(acc, r));
  }
  if (isa<ap::IntNegOp>(op)) {
    auto rs = ranges({0});
    if (!rs)
      return false;
    Interval r{num::neg((*rs)[0].hi), num::neg((*rs)[0].lo)};
    std::optional<Linear> linear;
    if (std::optional<Linear> la = linearOf(operands[0]))
      linear = combine(Linear{{}, num::integer(0)}, *la, num::integer(-1));
    return ring(
        r,
        [&](OpBuilder &bld, Value x, Value) -> Value {
          Value zero = hw::ConstantOp::create(
              bld, loc, APInt(x.getType().getIntOrFloatBitWidth(), 0));
          return comb::SubOp::create(bld, loc, zero, x);
        },
        linear);
  }
  if (isa<ap::IntDivOp, ap::IntFDivOp, ap::IntModOp>(op)) {
    auto rs = ranges({0, 1});
    if (!rs)
      return false;
    Interval a = (*rs)[0], b = (*rs)[1];
    if (num::compare(b.hi, num::integer(0)) <= 0)
      return unspecified();
    APInt bmin = maxOf(b.lo, num::integer(1));
    Interval r;
    bool isMod = isa<ap::IntModOp>(op);
    if (isMod) {
      r = {num::integer(0), num::sub(b.hi, num::integer(1))};
    } else {
      r = span({*num::fdiv(a.lo, bmin), *num::fdiv(a.lo, b.hi),
                *num::fdiv(a.hi, bmin), *num::fdiv(a.hi, b.hi)});
    }
    if (isPoint(r))
      return result(PValue::of(RuntimeValue::integer(r.lo)));
    // A dividend that is not negative and a positive divisor need no
    // correction of the rounding, and unsigned operations give the floor and
    // the remainder. They are two-state, since the divisor is never zero, so
    // that the canonicalizer turns a power of two into slices. They take the
    // unsigned widths of the operands, and the result the width of its
    // interval.
    if (num::compare(a.lo, num::integer(0)) >= 0 &&
        num::compare(b.lo, num::integer(1)) >= 0) {
      unsigned width =
          std::max({a.hi.getActiveBits(), b.hi.getActiveBits(), 1u});
      Value x = intAt(p, operands[0], width, loc);
      Value y = intAt(p, operands[1], width, loc);
      if (!x || !y)
        return false;
      OpBuilder bld = at(p);
      Value v = isMod ? comb::ModUOp::create(bld, loc, x, y, true).getResult()
                      : comb::DivUOp::create(bld, loc, x, y, true).getResult();
      unsigned w = widthOf(r);
      if (w < width) {
        v = comb::ExtractOp::create(bld, loc, bld.getIntegerType(w), v, 0);
      } else if (w > width) {
        Value zeros = hw::ConstantOp::create(bld, loc, APInt(w - width, 0));
        v = comb::ConcatOp::create(bld, loc, zeros, v);
      }
      return result(intValue(v, r));
    }
    unsigned width =
        std::max({widthOf(a), widthOf({bmin, b.hi}), widthOf(r)}) + 1;
    Value x = intAt(p, operands[0], width, loc);
    Value y = intAt(p, operands[1], width, loc);
    if (!x || !y)
      return false;
    OpBuilder bld = at(p);
    Value q = comb::DivSOp::create(bld, loc, x, y);
    Value m = comb::ModSOp::create(bld, loc, x, y);
    Value zero = hw::ConstantOp::create(bld, loc, APInt(width, 0));
    Value negative =
        comb::ICmpOp::create(bld, loc, comb::ICmpPredicate::slt, m, zero);
    Value v;
    if (isMod) {
      Value adjusted = comb::AddOp::create(bld, loc, m, y);
      v = comb::MuxOp::create(bld, loc, negative, adjusted, m);
    } else {
      Value one = hw::ConstantOp::create(bld, loc, APInt(width, 1));
      Value lower = comb::SubOp::create(bld, loc, q, one);
      v = comb::MuxOp::create(bld, loc, negative, lower, q);
    }
    unsigned w = widthOf(r);
    if (w < width)
      v = comb::ExtractOp::create(bld, loc, bld.getIntegerType(w), v, 0);
    return result(intValue(v, r));
  }
  if (isa<ap::IntShlOp, ap::IntShrOp>(op)) {
    auto rs = ranges({0, 1});
    if (!rs)
      return false;
    Interval a = (*rs)[0], s = (*rs)[1];
    if (num::compare(s.hi, num::integer(0)) < 0)
      return unspecified();
    APInt slo = maxOf(s.lo, num::integer(0));
    std::optional<uint64_t> shi = num::asSmall(s.hi, options.maxBits);
    if (!shi)
      return fail(loc, "shift amount without a small bound");
    bool left = isa<ap::IntShlOp>(op);
    auto shift = [&](const APInt &v, const APInt &amount) {
      return left ? *num::shl(v, amount, options.maxBits + 64)
                  : *num::shr(v, amount);
    };
    APInt hiAmount = num::integer(*shi);
    Interval r = span({shift(a.lo, slo), shift(a.lo, hiAmount),
                       shift(a.hi, slo), shift(a.hi, hiAmount)});
    if (isPoint(r))
      return result(PValue::of(RuntimeValue::integer(r.lo)));
    unsigned width =
        left ? widthOf(r)
             : std::max({widthOf(a), widthOf(r), widthOf({slo, hiAmount})});
    Value x = intAt(p, operands[0], width, loc);
    Value y = intAt(p, operands[1], width, loc);
    if (!x || !y)
      return false;
    OpBuilder bld = at(p);
    Value v = left ? comb::ShlOp::create(bld, loc, x, y).getResult()
                   : comb::ShrSOp::create(bld, loc, x, y).getResult();
    unsigned w = widthOf(r);
    if (w < width)
      v = comb::ExtractOp::create(bld, loc, bld.getIntegerType(w), v, 0);
    return result(intValue(v, r));
  }
  if (auto cmp = dyn_cast<ap::IntCmpOp>(op)) {
    auto rs = ranges({0, 1});
    if (!rs)
      return false;
    Interval a = (*rs)[0], b = (*rs)[1];
    int lowOrder = num::compare(a.hi, b.lo),
        highOrder = num::compare(a.lo, b.hi);
    std::optional<bool> known;
    switch (cmp.getPredicate()) {
    case ap::Predicate::eq:
    case ap::Predicate::ne:
      if (lowOrder < 0 || highOrder > 0)
        known = cmp.getPredicate() == ap::Predicate::ne;
      break;
    case ap::Predicate::lt:
      if (lowOrder < 0)
        known = true;
      else if (highOrder >= 0)
        known = false;
      break;
    case ap::Predicate::le:
      if (lowOrder <= 0)
        known = true;
      else if (highOrder > 0)
        known = false;
      break;
    case ap::Predicate::gt:
      if (highOrder > 0)
        known = true;
      else if (lowOrder <= 0)
        known = false;
      break;
    case ap::Predicate::ge:
      if (highOrder >= 0)
        known = true;
      else if (lowOrder < 0)
        known = false;
      break;
    }
    if (known)
      return result(PValue::of(RuntimeValue::boolean(*known)));
    unsigned width = std::max(widthOf(a), widthOf(b));
    Value x = intAt(p, operands[0], width, loc);
    Value y = intAt(p, operands[1], width, loc);
    if (!x || !y)
      return false;
    comb::ICmpPredicate pred = comb::ICmpPredicate::eq;
    switch (cmp.getPredicate()) {
    case ap::Predicate::eq:
      pred = comb::ICmpPredicate::eq;
      break;
    case ap::Predicate::ne:
      pred = comb::ICmpPredicate::ne;
      break;
    case ap::Predicate::lt:
      pred = comb::ICmpPredicate::slt;
      break;
    case ap::Predicate::le:
      pred = comb::ICmpPredicate::sle;
      break;
    case ap::Predicate::gt:
      pred = comb::ICmpPredicate::sgt;
      break;
    case ap::Predicate::ge:
      pred = comb::ICmpPredicate::sge;
      break;
    }
    OpBuilder bld = at(p);
    return result(PValue::dynamic(
        Dyn{comb::ICmpOp::create(bld, loc, pred, x, y), {}, {}}));
  }
  if (auto extract = dyn_cast<ap::IntExtractOp>(op)) {
    if (!operands[2].isStatic())
      return needStatic(p, op, 2, operands[2]);
    const APInt &w = operands[2].value.getInt();
    if (w.isNegative())
      return unspecified();
    std::optional<uint64_t> width = num::asSmall(w, options.maxBits);
    if (!width)
      return fail(loc, "slice exceeds the bit limit");
    if (*width == 0)
      return result(PValue::of(RuntimeValue::bits(APInt::getZeroWidth())));
    auto rs = ranges({0, 1});
    if (!rs)
      return false;
    Interval lo = (*rs)[1];
    if (num::compare(lo.hi, num::integer(0)) < 0)
      return unspecified();
    std::optional<uint64_t> maxLo = num::asSmall(lo.hi, options.maxBits);
    if (!maxLo)
      return fail(loc, "slice position without a small bound");
    unsigned total = std::max<unsigned>(widthOf((*rs)[0]), *maxLo + *width) + 1;
    Value x = intAt(p, operands[0], total, loc);
    if (!x)
      return false;
    OpBuilder bld = at(p);
    Type resultType = bld.getIntegerType(*width);
    if (isPoint(lo)) {
      return result(bitsOf(p, comb::ExtractOp::create(bld, loc, resultType, x,
                                                      lo.lo.getZExtValue())));
    }
    Value amount = intAt(p, operands[1], total, loc);
    if (!amount)
      return false;
    Value shifted = comb::ShrSOp::create(bld, loc, x, amount);
    return result(
        bitsOf(p, comb::ExtractOp::create(bld, loc, resultType, shifted, 0)));
  }
  if (auto assume = dyn_cast<ap::IntAssumeOp>(op)) {
    SmallVector<APInt> bounds;
    for (const PValue &b : ArrayRef(operands).drop_front()) {
      if (!b.isStatic() || b.value.getKind() != RuntimeValue::Kind::Int)
        return result(operands[0]);
      bounds.push_back(b.value.getInt());
    }
    Interval fact = span(bounds);
    PValue v = operands[0];
    if (v.kind == PValue::Kind::Unread) {
      InputInfo &info = inputs[v.input];
      if (info.initial.getKind() != RuntimeValue::Kind::Int)
        return result(v);
      // The range of an argument comes from its type and the configuration.
      if (!info.argument && !info.parameter)
        info.range = fact;
      return result(scalar(p, v, intType, loc));
    }
    if (v.kind != PValue::Kind::Dynamic || !v.dyn->range)
      return result(v);
    Interval r{maxOf(v.dyn->range->lo, fact.lo),
               minOf(v.dyn->range->hi, fact.hi)};
    if (num::compare(r.lo, r.hi) > 0)
      return result(v);
    if (isPoint(r))
      return result(PValue::of(RuntimeValue::integer(r.lo)));
    Value residual = v.dyn->residual;
    unsigned width = widthOf(r);
    if (width < residual.getType().getIntOrFloatBitWidth()) {
      OpBuilder bld = at(p);
      residual = comb::ExtractOp::create(bld, loc, bld.getIntegerType(width),
                                         residual, 0);
    }
    // The narrower integer is the same integer, with the same linear form.
    PValue narrowed = intValue(residual, r);
    attach(narrowed, linearOf(v));
    return result(narrowed);
  }

  // Minimum, maximum, and absolute value.
  if (isa<ap::IntMinOp, ap::IntMaxOp>(op)) {
    auto rs = ranges({0, 1});
    if (!rs)
      return false;
    Interval a = (*rs)[0], b = (*rs)[1];
    bool isMin = isa<ap::IntMinOp>(op);
    if (num::compare(a.hi, b.lo) <= 0)
      return result(isMin ? operands[0] : operands[1]);
    if (num::compare(b.hi, a.lo) <= 0)
      return result(isMin ? operands[1] : operands[0]);
    Interval r = isMin ? Interval{minOf(a.lo, b.lo), minOf(a.hi, b.hi)}
                       : Interval{maxOf(a.lo, b.lo), maxOf(a.hi, b.hi)};
    unsigned width = std::max(widthOf(a), widthOf(b));
    Value x = intAt(p, operands[0], width, loc);
    Value y = intAt(p, operands[1], width, loc);
    if (!x || !y)
      return false;
    OpBuilder bld = at(p);
    Value less = comb::ICmpOp::create(bld, loc, comb::ICmpPredicate::slt, x, y);
    Value v = isMin ? comb::MuxOp::create(bld, loc, less, x, y).getResult()
                    : comb::MuxOp::create(bld, loc, less, y, x).getResult();
    return result(intValue(v, r));
  }
  if (isa<ap::IntAbsOp>(op)) {
    auto rs = ranges({0});
    if (!rs)
      return false;
    Interval a = (*rs)[0];
    if (num::compare(a.lo, num::integer(0)) >= 0)
      return result(operands[0]);
    Interval r = num::compare(a.hi, num::integer(0)) <= 0
                     ? Interval{num::neg(a.hi), num::neg(a.lo)}
                     : Interval{num::integer(0), maxOf(num::neg(a.lo), a.hi)};
    unsigned width = std::max(widthOf(a), widthOf(r));
    Value x = intAt(p, operands[0], width, loc);
    if (!x)
      return false;
    OpBuilder bld = at(p);
    Value zero = hw::ConstantOp::create(bld, loc, APInt(width, 0));
    Value negated = comb::SubOp::create(bld, loc, zero, x);
    Value negative =
        comb::ICmpOp::create(bld, loc, comb::ICmpPredicate::slt, x, zero);
    return result(
        intValue(comb::MuxOp::create(bld, loc, negative, negated, x), r));
  }

  // Bitvectors.
  auto slice = [&](ArrayRef<Segment> segments, uint64_t from, uint64_t to) {
    SmallVector<Segment> out;
    uint64_t offset = 0;
    for (const Segment &s : segments) {
      uint64_t begin = std::max<uint64_t>(offset, from);
      uint64_t end = std::min<uint64_t>(offset + s.width, to);
      if (begin < end) {
        Segment part = s;
        part.width = end - begin;
        if (s.constant)
          part.constant = s.constant->extractBits(end - begin, begin - offset);
        else
          part.low = s.low + (begin - offset);
        out.push_back(part);
      }
      offset += s.width;
    }
    return out;
  };
  auto zeros = [](uint64_t count) {
    Segment s;
    s.width = count;
    s.constant = APInt(std::max<uint64_t>(count, 1), 0).trunc(count);
    return s;
  };
  // Returns copies of the most significant bit of a bitvector.
  auto signBits = [&](ArrayRef<Segment> segments, uint64_t width,
                      uint64_t count) -> std::optional<Segment> {
    SmallVector<Segment> top = slice(segments, width - 1, width);
    Segment s;
    s.width = count;
    if (top.front().constant) {
      s.constant = top.front().constant->getBoolValue()
                       ? APInt::getAllOnes(count)
                       : APInt(std::max<uint64_t>(count, 1), 0).trunc(count);
      return s;
    }
    OpBuilder bld = at(p);
    Value bit = this->slice(p, top.front().residual, top.front().low, 1, loc);
    s.residual = count == 1 ? bit
                            : comb::ReplicateOp::create(
                                  bld, loc, bld.getIntegerType(count), bit)
                                  .getResult();
    s.low = 0;
    return s;
  };
  if (isa<ap::BitsShlOp, ap::BitsLShrOp, ap::BitsAShrOp, ap::BitsRotrOp,
          ap::BitsRotlOp>(op)) {
    std::optional<SmallVector<Segment>> x = segmentsOf(p, operands[0], loc);
    if (!x)
      return false;
    uint64_t width = 0;
    for (const Segment &s : *x)
      width += s.width;
    if (width == 0)
      return result(operands[0]);
    bool rotate = isa<ap::BitsRotrOp, ap::BitsRotlOp>(op);
    if (operands[1].isStatic()) {
      const APInt &amount = operands[1].value.getInt();
      if (amount.isNegative())
        return unspecified();
      std::optional<uint64_t> small = num::asSmall(amount, UINT32_MAX);
      uint64_t k = small ? *small : UINT32_MAX;
      SmallVector<Segment> out;
      if (rotate) {
        uint64_t w64 = width;
        uint64_t r =
            small
                ? k % w64
                : amount.urem(APInt(amount.getBitWidth(), w64)).getZExtValue();
        if (isa<ap::BitsRotlOp>(op))
          r = (w64 - r) % w64;
        out = slice(*x, r, width);
        out.append(slice(*x, 0, r));
      } else if (isa<ap::BitsShlOp>(op)) {
        if (k >= width) {
          out.push_back(zeros(width));
        } else {
          out.push_back(zeros(k));
          out.append(slice(*x, 0, width - k));
        }
      } else if (isa<ap::BitsLShrOp>(op)) {
        if (k >= width) {
          out.push_back(zeros(width));
        } else {
          out = slice(*x, k, width);
          out.push_back(zeros(k));
        }
      } else {
        k = std::min<uint64_t>(k, width - 1);
        out = slice(*x, k, width);
        if (k) {
          std::optional<Segment> sign = signBits(*x, width, k);
          if (!sign)
            return false;
          out.push_back(*sign);
        }
      }
      return result(bitsValue(std::move(out)));
    }
    std::optional<Interval> r = rangeOf(operands[1]);
    if (!r)
      return fail(loc, "shift amount without a bounded range");
    if (num::compare(r->hi, num::integer(0)) < 0)
      return unspecified();
    Value value =
        materialize(p, operands[0], op.getOperand(0).getType(), {}, loc);
    unsigned wide =
        std::max<unsigned>(widthOf(*r), llvm::Log2_64_Ceil(width + 1) + 1);
    Value amount = intAt(p, operands[1], wide, loc);
    if (!value || !amount)
      return false;
    OpBuilder bld = at(p);
    Type type = bld.getIntegerType(width);
    auto toWidth = [&](Value v) -> Value {
      unsigned have = v.getType().getIntOrFloatBitWidth();
      if (have == width)
        return v;
      if (have > width)
        return comb::ExtractOp::create(bld, loc, type, v, 0);
      return comb::createZExt(bld, loc, v, width);
    };
    Value limit = hw::ConstantOp::create(bld, loc, APInt(wide, width));
    if (rotate) {
      Value m = toWidth(comb::ModUOp::create(bld, loc, amount, limit));
      Value full = hw::ConstantOp::create(bld, loc, APInt(width, width));
      Value rest = comb::SubOp::create(bld, loc, full, m);
      bool right = isa<ap::BitsRotrOp>(op);
      Value a = right ? comb::ShrUOp::create(bld, loc, value, m).getResult()
                      : comb::ShlOp::create(bld, loc, value, m).getResult();
      Value b = right ? comb::ShlOp::create(bld, loc, value, rest).getResult()
                      : comb::ShrUOp::create(bld, loc, value, rest).getResult();
      return result(bitsOf(p, comb::OrOp::create(bld, loc, a, b)));
    }
    bool fits = num::compare(r->hi, num::integer(width)) < 0;
    Value big = fits ? Value()
                     : comb::ICmpOp::create(bld, loc, comb::ICmpPredicate::uge,
                                            amount, limit)
                           .getResult();
    Value shifted;
    if (isa<ap::BitsAShrOp>(op)) {
      Value top = hw::ConstantOp::create(bld, loc, APInt(wide, width - 1));
      Value clamped =
          fits ? amount
               : comb::MuxOp::create(bld, loc, big, top, amount).getResult();
      shifted = comb::ShrSOp::create(bld, loc, value, toWidth(clamped));
      return result(bitsOf(p, shifted));
    }
    Value a = toWidth(amount);
    shifted = isa<ap::BitsShlOp>(op)
                  ? comb::ShlOp::create(bld, loc, value, a).getResult()
                  : comb::ShrUOp::create(bld, loc, value, a).getResult();
    if (!fits) {
      Value zero = hw::ConstantOp::create(bld, loc, APInt(width, 0));
      shifted = comb::MuxOp::create(bld, loc, big, zero, shifted);
    }
    return result(bitsOf(p, shifted));
  }
  if (isa<ap::BitsZExtOp, ap::BitsSExtOp, ap::BitsReplicateOp>(op)) {
    if (!operands[1].isStatic())
      return needStatic(p, op, 1, operands[1]);
    std::optional<SmallVector<Segment>> x = segmentsOf(p, operands[0], loc);
    if (!x)
      return false;
    uint64_t width = 0;
    for (const Segment &s : *x)
      width += s.width;
    std::optional<uint64_t> n =
        num::asSmall(operands[1].value.getInt(), options.maxBits);
    if (!n)
      return operands[1].value.getInt().isNegative()
                 ? unspecified()
                 : fail(loc, "a value exceeds the bit limit");
    SmallVector<Segment> out;
    if (isa<ap::BitsReplicateOp>(op)) {
      if (*n == 0)
        return result(PValue::of(RuntimeValue::bits(APInt::getZeroWidth())));
      if (width == 0 || *n % width != 0)
        return unspecified();
      for (uint64_t i = 0; i < *n / width; ++i)
        out.append(x->begin(), x->end());
      return result(bitsValue(std::move(out)));
    }
    if (*n < width || (isa<ap::BitsSExtOp>(op) && width == 0))
      return unspecified();
    out = *x;
    if (*n > width) {
      if (isa<ap::BitsZExtOp>(op)) {
        out.push_back(zeros(*n - width));
      } else {
        std::optional<Segment> sign = signBits(*x, width, *n - width);
        if (!sign)
          return false;
        out.push_back(*sign);
      }
    }
    return result(bitsValue(std::move(out)));
  }
  auto bitsOperand = [&](size_t i) -> Value {
    return materialize(p, operands[i], op.getOperand(i).getType(), {}, loc);
  };
  auto widthOfBits = [&](const PValue &v) -> unsigned {
    if (v.isStatic())
      return v.value.getBits().getBitWidth();
    return bitsWidth(*v.dyn);
  };
  if (isa<ap::BitsWidthOp>(op))
    return result(
        PValue::of(RuntimeValue::integer(APInt(64, widthOfBits(operands[0])))));
  if (isa<ap::BitsAddOp, ap::BitsSubOp, ap::BitsAndOp, ap::BitsOrOp,
          ap::BitsXorOp>(op)) {
    if (widthOfBits(operands[0]) != widthOfBits(operands[1]))
      return unspecified();
    // The offsets of the operands from a common base, so that the difference
    // of two bitvectors computed from the same one is static.
    auto offsetOf = [](const PValue &v) -> std::optional<Offset> {
      if (v.isStatic())
        return Offset{nullptr, v.value.getBits()};
      if (v.offset)
        return *v.offset;
      if (v.kind != PValue::Kind::Dynamic || v.dyn->segments.empty())
        return std::nullopt;
      return Offset{v.dyn, APInt(bitsWidth(*v.dyn), 0)};
    };
    // A bitwise operation with a static operand that decides every bit the
    // other leaves dynamic is static, as testing the fixed bits of a byte is.
    if (isa<ap::BitsAndOp, ap::BitsOrOp, ap::BitsXorOp>(op) &&
        operands[0].isStatic() != operands[1].isStatic()) {
      const PValue &mask = operands[0].isStatic() ? operands[0] : operands[1];
      const PValue &other = operands[0].isStatic() ? operands[1] : operands[0];
      const APInt &c = mask.value.getBits();
      if (other.kind == PValue::Kind::Dynamic && !other.dyn->segments.empty()) {
        APInt known(c.getBitWidth(), 0);
        bool decided = true;
        unsigned offset = 0;
        for (const Segment &seg : other.dyn->segments) {
          for (unsigned i = 0; i < seg.width && decided; ++i) {
            unsigned bit = offset + i;
            bool m = c[bit];
            if (isa<ap::BitsAndOp>(op) && !m)
              continue;
            if (isa<ap::BitsOrOp>(op) && m) {
              known.setBit(bit);
              continue;
            }
            if (!seg.constant) {
              decided = false;
              break;
            }
            if ((*seg.constant)[i] != (isa<ap::BitsXorOp>(op) && m))
              known.setBit(bit);
          }
          offset += seg.width;
        }
        if (decided)
          return result(PValue::of(RuntimeValue::bits(known)));
      }
    }
    std::optional<Offset> offset;
    if (isa<ap::BitsAddOp, ap::BitsSubOp>(op)) {
      std::optional<Offset> x = offsetOf(operands[0]),
                            y = offsetOf(operands[1]);
      bool sub = isa<ap::BitsSubOp>(op);
      if (x && y && x->base && y->base && sub &&
          sameSegments(*x->base, *y->base))
        return result(
            PValue::of(RuntimeValue::bits(x->constant - y->constant)));
      if (x && y && (!x->base || !y->base) && (x->base || y->base) &&
          (!sub || !y->base))
        offset =
            Offset{x->base ? x->base : y->base,
                   sub ? x->constant - y->constant : x->constant + y->constant};
    }
    Value a = bitsOperand(0), b = bitsOperand(1);
    if (!a || !b)
      return false;
    OpBuilder bld = at(p);
    Value r = llvm::TypeSwitch<Operation *, Value>(&op)
                  .Case([&](ap::BitsAddOp) {
                    return comb::AddOp::create(bld, loc, a, b);
                  })
                  .Case([&](ap::BitsSubOp) {
                    return comb::SubOp::create(bld, loc, a, b);
                  })
                  .Case([&](ap::BitsAndOp) {
                    return comb::AndOp::create(bld, loc, a, b);
                  })
                  .Case([&](ap::BitsOrOp) {
                    return comb::OrOp::create(bld, loc, a, b);
                  })
                  .Default([&](Operation *) {
                    return comb::XorOp::create(bld, loc, a, b);
                  });
    PValue v = bitsOf(p, r);
    if (offset)
      v.offset = std::make_shared<const Offset>(std::move(*offset));
    return result(v);
  }
  if (isa<ap::BitsClmulOp>(op)) {
    unsigned width = widthOfBits(operands[0]) + widthOfBits(operands[1]);
    if (widthOfBits(operands[0]) == 0 || widthOfBits(operands[1]) == 0)
      return result(PValue::of(RuntimeValue::bits(APInt(width, 0))));
    // A static operand selects the shifted copies of the other, which are
    // the same whichever operand is shifted.
    for (size_t k = 0; k < 2; ++k) {
      if (!operands[k].isStatic())
        continue;
      const APInt &c = operands[k].value.getBits();
      if (c.isZero())
        return result(PValue::of(RuntimeValue::bits(APInt(width, 0))));
      Value other = bitsOperand(1 - k);
      if (!other)
        return false;
      OpBuilder bld = at(p);
      Value wide = comb::createZExt(bld, loc, other, width);
      Value r;
      for (unsigned i = 0; i < c.getBitWidth(); ++i) {
        if (!c[i])
          continue;
        Value term =
            i == 0 ? wide
                   : comb::ShlOp::create(
                         bld, loc, wide,
                         hw::ConstantOp::create(bld, loc, APInt(width, i)))
                         .getResult();
        r = r ? comb::XorOp::create(bld, loc, r, term).getResult() : term;
      }
      return result(bitsOf(p, r));
    }
    Value a = bitsOperand(0), b = bitsOperand(1);
    if (!a || !b)
      return false;
    OpBuilder bld = at(p);
    Value r = ISA::ClmulOp::create(bld, loc, bld.getIntegerType(width), a, b);
    return result(bitsOf(p, r));
  }
  if (isa<ap::BitsNotOp>(op)) {
    std::optional<SmallVector<Segment>> segments =
        segmentsOf(p, operands[0], loc);
    if (!segments)
      return false;
    SmallVector<Segment> flipped;
    for (Segment s : *segments) {
      if (s.constant) {
        s.constant = ~*s.constant;
      } else {
        OpBuilder bld = at(p);
        Value piece =
            s.low == 0 &&
                    s.width == s.residual.getType().getIntOrFloatBitWidth()
                ? s.residual
                : comb::ExtractOp::create(bld, loc, bld.getIntegerType(s.width),
                                          s.residual, s.low)
                      .getResult();
        s.residual = comb::createOrFoldNot(bld, loc, piece);
        s.low = 0;
      }
      flipped.push_back(s);
    }
    return result(bitsValue(std::move(flipped)));
  }
  if (auto cmp = dyn_cast<ap::BitsCmpOp>(op)) {
    if (widthOfBits(operands[0]) != widthOfBits(operands[1]))
      return unspecified();
    // Bitvectors that differ in a bit both fix compare statically.
    std::optional<SmallVector<Segment>> left = segmentsOf(p, operands[0], loc);
    std::optional<SmallVector<Segment>> right = segmentsOf(p, operands[1], loc);
    if (left && right) {
      auto fixedBits = [](ArrayRef<Segment> segments) {
        SmallVector<std::optional<bool>> bits;
        for (const Segment &s : segments)
          for (unsigned i = 0; i < s.width; ++i)
            bits.push_back(s.constant ? std::optional<bool>((*s.constant)[i])
                                      : std::nullopt);
        return bits;
      };
      SmallVector<std::optional<bool>> l = fixedBits(*left);
      SmallVector<std::optional<bool>> r = fixedBits(*right);
      if (l.size() == r.size() && llvm::any_of(llvm::zip(l, r), [](auto pair) {
            auto [x, y] = pair;
            return x && y && *x != *y;
          }))
        return result(PValue::of(
            RuntimeValue::boolean(cmp.getPredicate() != ap::Predicate::eq)));
      if (sameBits(*left, *right))
        return result(PValue::of(
            RuntimeValue::boolean(cmp.getPredicate() == ap::Predicate::eq)));
      if (l.size() == r.size() && excludedEquality(*left, r))
        return result(PValue::of(
            RuntimeValue::boolean(cmp.getPredicate() != ap::Predicate::eq)));
      if (l.size() == r.size() && excludedEquality(*right, l))
        return result(PValue::of(
            RuntimeValue::boolean(cmp.getPredicate() != ap::Predicate::eq)));
    }
    Value a = bitsOperand(0), b = bitsOperand(1);
    if (!a || !b)
      return false;
    OpBuilder bld = at(p);
    auto pred = cmp.getPredicate() == ap::Predicate::eq
                    ? comb::ICmpPredicate::eq
                    : comb::ICmpPredicate::ne;
    return result(PValue::dynamic(
        Dyn{comb::ICmpOp::create(bld, loc, pred, a, b), {}, {}}));
  }
  if (isa<ap::BitsConcatOp>(op)) {
    SmallVector<Segment> segments;
    for (PValue &v : llvm::reverse(operands)) {
      std::optional<SmallVector<Segment>> s = segmentsOf(p, v, loc);
      if (!s)
        return fail(loc, "concatenation of an unknown bitvector");
      segments.append(s->begin(), s->end());
    }
    return result(bitsValue(std::move(segments)));
  }
  if (auto extract = dyn_cast<ap::BitsExtractOp>(op)) {
    if (!operands[2].isStatic())
      return needStatic(p, op, 2, operands[2]);
    unsigned size = widthOfBits(operands[0]);
    std::optional<uint64_t> width =
        num::asSmall(operands[2].value.getInt(), size);
    if (!width)
      return unspecified();
    if (operands[1].isStatic()) {
      std::optional<uint64_t> lo =
          num::asSmall(operands[1].value.getInt(), size);
      if (!lo || *lo + *width > size)
        return unspecified();
      std::optional<SmallVector<Segment>> segments =
          segmentsOf(p, operands[0], loc);
      if (!segments)
        return false;
      SmallVector<Segment> slice;
      uint64_t offset = 0;
      for (const Segment &s : *segments) {
        uint64_t begin = std::max<uint64_t>(offset, *lo);
        uint64_t end = std::min<uint64_t>(offset + s.width, *lo + *width);
        if (begin < end) {
          Segment part = s;
          part.width = end - begin;
          if (s.constant)
            part.constant =
                s.constant->extractBits(end - begin, begin - offset);
          else
            part.low = s.low + (begin - offset);
          slice.push_back(part);
        }
        offset += s.width;
      }
      return result(bitsValue(std::move(slice)));
    }
    if (*width == 0)
      return result(PValue::of(RuntimeValue::bits(APInt::getZeroWidth())));
    Value x = bitsOperand(0);
    Value amount = intAt(p, operands[1], size, loc);
    if (!x || !amount)
      return false;
    OpBuilder bld = at(p);
    Value shifted = comb::ShrUOp::create(bld, loc, x, amount);
    return result(
        bitsOf(p, comb::ExtractOp::create(bld, loc, bld.getIntegerType(*width),
                                          shifted, 0)));
  }
  if (auto insert = dyn_cast<ap::BitsInsertOp>(op)) {
    unsigned size = widthOfBits(operands[0]);
    unsigned width = widthOfBits(operands[2]);
    if (operands[1].isStatic()) {
      std::optional<uint64_t> lo =
          num::asSmall(operands[1].value.getInt(), size);
      if (!lo || *lo + width > size)
        return unspecified();
      std::optional<SmallVector<Segment>> base =
          segmentsOf(p, operands[0], loc);
      std::optional<SmallVector<Segment>> value =
          segmentsOf(p, operands[2], loc);
      if (!base || !value)
        return fail(loc, "insertion into an unknown bitvector");
      SmallVector<Segment> out;
      auto copy = [&](uint64_t from, uint64_t to) {
        uint64_t offset = 0;
        for (const Segment &s : *base) {
          uint64_t begin = std::max<uint64_t>(offset, from);
          uint64_t end = std::min<uint64_t>(offset + s.width, to);
          if (begin < end) {
            Segment part = s;
            part.width = end - begin;
            if (s.constant)
              part.constant =
                  s.constant->extractBits(end - begin, begin - offset);
            else
              part.low = s.low + (begin - offset);
            out.push_back(part);
          }
          offset += s.width;
        }
      };
      copy(0, *lo);
      out.append(value->begin(), value->end());
      copy(*lo + width, size);
      return result(bitsValue(std::move(out)));
    }
    if (width == 0)
      return result(operands[0]);
    Value x = bitsOperand(0), v = bitsOperand(2);
    Value amount = intAt(p, operands[1], size, loc);
    if (!x || !v || !amount)
      return false;
    OpBuilder bld = at(p);
    Value wide = comb::createZExt(bld, loc, v, size);
    Value ones = comb::createZExt(
        bld, loc, hw::ConstantOp::create(bld, loc, APInt::getAllOnes(width)),
        size);
    Value mask = comb::ShlOp::create(bld, loc, ones, amount);
    Value kept =
        comb::AndOp::create(bld, loc, x, comb::createOrFoldNot(bld, loc, mask));
    Value placed = comb::ShlOp::create(bld, loc, wide, amount);
    return result(bitsOf(p, comb::OrOp::create(bld, loc, kept, placed)));
  }
  if (isa<ap::BitsToUIntOp, ap::BitsToSIntOp>(op)) {
    unsigned width = widthOfBits(operands[0]);
    if (width == 0)
      return isa<ap::BitsToUIntOp>(op)
                 ? result(PValue::of(RuntimeValue::integer(APInt(1, 0))))
                 : unspecified();
    Value x = bitsOperand(0);
    if (!x)
      return false;
    OpBuilder bld = at(p);
    if (isa<ap::BitsToSIntOp>(op))
      return result(
          intValue(x, {APInt::getSignedMinValue(width).sext(width + 1),
                       APInt::getSignedMaxValue(width).sext(width + 1)}));
    APInt lo(width, 0), hi(width, 0);
    std::optional<SmallVector<Segment>> segments =
        segmentsOf(p, operands[0], loc);
    if (!segments)
      return false;
    unsigned offset = 0;
    for (const Segment &s : *segments) {
      if (s.constant) {
        lo.insertBits(*s.constant, offset);
        hi.insertBits(*s.constant, offset);
      } else {
        hi.insertBits(APInt::getAllOnes(s.width), offset);
      }
      offset += s.width;
    }
    Value wide = comb::createZExt(bld, loc, x, width + 1);
    return result(intValue(wide, {num::toUInt(lo), num::toUInt(hi)}));
  }
  if (isa<ap::BitsHighestSetBitOp, ap::BitsLowestSetBitOp, ap::BitsCountOnesOp>(
          op)) {
    std::optional<SmallVector<Segment>> segments =
        segmentsOf(p, operands[0], loc);
    if (!segments)
      return false;
    BitScan kind = isa<ap::BitsHighestSetBitOp>(op)  ? BitScan::Highest
                   : isa<ap::BitsLowestSetBitOp>(op) ? BitScan::Lowest
                                                     : BitScan::Count;
    return result(bitScan(p, *segments, kind, loc));
  }
  if (auto assume = dyn_cast<ap::BitsAssumeWidthOp>(op))
    return result(operands[0]);

  // Booleans and enumerations.
  if (isa<arith::XOrIOp, arith::CmpIOp>(op)) {
    Value a = materialize(p, operands[0], op.getOperand(0).getType(), {}, loc);
    Value b = materialize(p, operands[1], op.getOperand(1).getType(), {}, loc);
    if (!a || !b)
      return false;
    OpBuilder bld = at(p);
    Value r;
    if (auto c = dyn_cast<arith::CmpIOp>(op))
      r = arith::CmpIOp::create(bld, loc, c.getPredicate(), a, b);
    else
      r = arith::XOrIOp::create(bld, loc, a, b);
    return result(PValue::dynamic(Dyn{r, {}, {}}));
  }
  // A string has no residual form, so the printed form of a dynamic value is
  // an unspecified string, as messages need.
  if (isa<ISA::ToStringOp>(op))
    return unspecified();
  if (auto eq = dyn_cast<ISA::EnumEqOp>(op)) {
    Type type = eq.getLhs().getType();
    // Every value of an enumeration of one label holds that label.
    if (llvm::cast<ISA::EnumType>(type).getLabels().size() == 1)
      return result(PValue::of(RuntimeValue::boolean(true)));
    // A label outside the possible labels of the other operand compares
    // statically, as does the only possible label. An unread input holds the
    // labels that the configuration and the branches of the path allow.
    for (PValue &v : operands)
      v = scalar(p, v, type, loc);
    if (operands[0].isStatic() && operands[1].isStatic())
      return result(PValue::of(RuntimeValue::boolean(
          equal(operands[0].value, operands[1].value))));
    for (unsigned i = 0; i < 2; ++i) {
      const PValue &x = operands[i], &y = operands[1 - i];
      if (x.kind != PValue::Kind::Dynamic || !x.dyn->labels || !y.isStatic() ||
          y.value.getKind() != RuntimeValue::Kind::Label)
        continue;
      unsigned label = y.value.getLabel();
      if (!llvm::is_contained(*x.dyn->labels, label))
        return result(PValue::of(RuntimeValue::boolean(false)));
      if (x.dyn->labels->size() == 1)
        return result(PValue::of(RuntimeValue::boolean(true)));
    }
    Value a = materialize(p, operands[0], type, type, loc);
    Value b = materialize(p, operands[1], type, type, loc);
    if (!a || !b)
      return false;
    OpBuilder bld = at(p);
    return result(
        PValue::dynamic(Dyn{ISA::EnumEqOp::create(bld, loc, a, b), {}, {}}));
  }
  if (auto index = dyn_cast<ISA::EnumIndexOp>(op)) {
    // The position of a dynamic label selects among the positions of the
    // labels.
    auto enumType = llvm::cast<ISA::EnumType>(index.getValue().getType());
    Value a = materialize(p, operands[0], enumType, enumType, loc);
    if (!a)
      return false;
    unsigned count = enumType.getLabels().size();
    Interval range{num::integer(0), num::integer(count - 1)};
    unsigned width = widthOf(range);
    OpBuilder bld = at(p);
    Value acc = constant(p, APInt(width, 0), loc);
    for (unsigned i = 1; i < count; ++i) {
      Value label = ISA::EnumConstantOp::create(
          bld, loc, enumType, llvm::cast<StringAttr>(enumType.getLabels()[i]));
      Value is = ISA::EnumEqOp::create(bld, loc, a, label);
      acc = arith::SelectOp::create(bld, loc, is,
                                    constant(p, APInt(width, i), loc), acc);
    }
    return result(intValue(acc, range));
  }
  return fail(loc, "unsupported operation on dynamic values: " +
                       op.getName().getStringRef());
}

//===----------------------------------------------------------------------===//
// Roots
//===----------------------------------------------------------------------===//

bool Specializer::specializeRoot(const Root &root) {
  // The state of a previous root is not carried into this one, and each root
  // has a budget of operations of its own.
  function = nullptr;
  steps = 0;
  inputs.clear();
  source = lookupFunction(module, root.function);
  if (!source || source.isExternal())
    return fail(module.getLoc(), "unknown root function " + root.function);
  Location loc = source.getLoc();
  unsigned expected = root.encoding.empty() ? 0 : 1;
  bool unitArgument = root.encoding.empty() && takesUnit(source);
  // A root without an encoding whose function takes arguments other than
  // the unit value takes them as inputs.
  typedRoot = root.encoding.empty() && !unitArgument &&
              source.getNumArguments() > 0;
  if (source.getNumArguments() != expected && !unitArgument && !typedRoot)
    return fail(loc, "root " + root.name + " takes " +
                         Twine(source.getNumArguments()) +
                         " arguments, expected " + Twine(expected));
  if (!typedRoot && !root.arguments.empty())
    return fail(loc, "root " + root.name +
                         " takes no arguments that the configuration names");
  if (typedRoot && source.getNumResults() > 1)
    return fail(loc, "root " + root.name + " returns more than one value");
  argNames.clear();
  argRanges.clear();
  argLabels.clear();
  rootInputs.clear();
  choices.clear();
  initialGlobals.clear();
  exits.clear();
  argSlices.clear();
  conditions.clear();
  splitting.clear();
  encoding = root.encoding;
  encodingRuns.clear();
  exclude.assign(root.exclude.begin(), root.exclude.end());
  fixedUsed = false;
  OpBuilder b = OpBuilder::atBlockEnd(residual.getBody());
  function = func::FuncOp::create(b, loc, root.name, b.getFunctionType({}, {}));
  entry = function.addEntryBlock();

  // The encoding is split into runs of free bits, and every split range is a
  // run of its own.
  struct Run {
    unsigned low, width;
    Value argument;
    std::optional<size_t> split;
  };
  SmallVector<Run> runs;
  unsigned window = root.encoding.size();
  if (!root.encoding.empty()) {
    auto splitOf = [&](unsigned bit) -> std::optional<size_t> {
      for (auto [i, s] : llvm::enumerate(root.splits))
        if (bit <= s.first && bit >= s.second)
          return i;
      return std::nullopt;
    };
    for (unsigned bit = 0; bit < window; ++bit) {
      if (root.encoding[window - 1 - bit] != 'x')
        continue;
      std::optional<size_t> split = splitOf(bit);
      if (!runs.empty() && runs.back().low + runs.back().width == bit &&
          runs.back().split == split)
        ++runs.back().width;
      else
        runs.push_back({bit, 1, {}, split});
    }
    for (Run &run : runs) {
      run.argument =
          addArgument(b.getIntegerType(run.width),
                      "encoding[" + std::to_string(run.low + run.width - 1) +
                          ":" + std::to_string(run.low) + "]",
                      std::nullopt, loc);
      encodingRuns[run.argument] = run.low;
    }
  }

  // The arguments of a root that takes them have the shapes that the
  // function the frontend names in isa.arguments returns.
  SmallVector<PValue> rootArgs;
  if (typedRoot) {
    llvm::Expected<SmallVector<ArgumentShape>> shapes =
        argumentShapes(root, source, machine);
    if (!shapes)
      return fail(loc, llvm::toString(shapes.takeError()));
    for (auto [i, shape] : llvm::enumerate(*shapes)) {
      std::optional<PValue> v = rootArgument(
          root, shape, shape.value,
          {unsigned(i), {}, source.getArgumentTypes()[i]}, loc);
      if (!v)
        return false;
      rootArgs.push_back(*v);
    }
  }

  // Each assignment of the split ranges is specialized separately, after a
  // dispatch on their values.
  unsigned splitBits = 0;
  for (auto [high, low] : root.splits)
    splitBits += high - low + 1;
  if (splitBits > 8)
    return fail(loc, "too many assignments of split bits");
  uint64_t assignments = uint64_t(1) << splitBits;
  Block *dispatch = entry;
  for (uint64_t a = 0; a < assignments && !failed; ++a) {
    auto valueOf = [&](size_t split) {
      uint64_t shift = 0;
      for (size_t k = 0; k < split; ++k)
        shift += root.splits[k].first - root.splits[k].second + 1;
      unsigned width = root.splits[split].first - root.splits[split].second + 1;
      return (a >> shift) & ((uint64_t(1) << width) - 1);
    };
    Block *body = dispatch;
    if (a + 1 < assignments) {
      body = new Block();
      Block *next = new Block();
      function.getBody().push_back(body);
      function.getBody().push_back(next);
      OpBuilder db = OpBuilder::atBlockEnd(dispatch);
      Value condition;
      for (Run &run : runs) {
        if (!run.split)
          continue;
        unsigned splitLow = root.splits[*run.split].second;
        uint64_t v = valueOf(*run.split) >> (run.low - splitLow);
        Value c = hw::ConstantOp::create(
            db, loc, APInt(run.width, v & ((uint64_t(1) << run.width) - 1)));
        Value eq = comb::ICmpOp::create(db, loc, comb::ICmpPredicate::eq,
                                        run.argument, c);
        condition =
            condition ? comb::AndOp::create(db, loc, condition, eq).getResult()
                      : eq;
      }
      cf::CondBranchOp::create(db, loc, condition, body, next);
      dispatch = next;
    }
    Path p;
    auto frame = std::make_shared<Frame>();
    frame->func = source;
    p.frames.push_back(frame);
    p.insert = body;
    SmallVector<PValue> args;
    if (!root.encoding.empty()) {
      SmallVector<Segment> segments;
      size_t next = 0;
      for (unsigned bit = 0; bit < window;) {
        if (next < runs.size() && runs[next].low == bit) {
          Run &run = runs[next++];
          Segment s;
          s.width = run.width;
          if (run.split) {
            unsigned splitLow = root.splits[*run.split].second;
            s.constant =
                APInt(run.width, valueOf(*run.split) >> (run.low - splitLow));
          } else {
            s.residual = run.argument;
          }
          segments.push_back(s);
          bit += run.width;
          continue;
        }
        Segment s;
        s.width = 1;
        s.constant = APInt(1, root.encoding[window - 1 - bit] == '1');
        segments.push_back(s);
        ++bit;
      }
      args.push_back(bitsValue(std::move(segments)));
    }
    if (unitArgument)
      args.push_back(PValue::of(RuntimeValue::aggregate({})));
    if (typedRoot)
      args = rootArgs;
    enter(p, &source.getBody().front(), args);
    runPath(std::move(p), nullptr, 1);
  }
  if (failed)
    return false;
  return finalize(loc);
}

/// Returns the value of an argument of a root, or of a field of one, with the
/// shape the frontend gives it. Each leaf is an input, or holds the value the
/// configuration gives it, and a configured pattern or set of labels
/// restricts an input as a pin does.
std::optional<PValue> Specializer::rootArgument(const Root &root,
                                                const ArgumentShape &argument,
                                                const RuntimeValue &shape,
                                                ArgumentPath where,
                                                Location loc) {
  std::string name = formatArgument(source, where);
  const std::string *text = nullptr;
  for (auto &[path, value] : root.arguments)
    if (std::optional<ArgumentPath> configured = resolveArgument(source, path))
      if (configured->index == where.index && configured->path == where.path)
        text = &value;
  if (auto structType = llvm::dyn_cast<hw::StructType>(where.type)) {
    if (text) {
      fail(loc, "the argument " + name +
                    " is a structure, whose fields the configuration names");
      return std::nullopt;
    }
    if (shape.getKind() != RuntimeValue::Kind::Aggregate ||
        shape.getElements().size() != structType.getElements().size()) {
      fail(loc, "the argument " + name + " has no shape");
      return std::nullopt;
    }
    std::vector<PValue> elements;
    for (auto [i, field] : llvm::enumerate(structType.getElements())) {
      ArgumentPath child = where;
      child.path.push_back(i);
      child.type = field.type;
      std::optional<PValue> v =
          rootArgument(root, argument, shape.getElements()[i], child, loc);
      if (!v)
        return std::nullopt;
      elements.push_back(std::move(*v));
    }
    return PValue::aggregate(std::move(elements));
  }
  if (llvm::isa<ISA::ArrayType>(where.type)) {
    fail(loc, "the argument " + name + " is an array, which a root does not "
                                       "take as an input");
    return std::nullopt;
  }
  InputInfo info;
  info.parameter = where.index;
  info.path = where.path;
  info.type = where.type;
  info.initial = shape;
  if (shape.getKind() == RuntimeValue::Kind::Int)
    return integerArgument(argument, std::move(info), text, loc);
  if (text) {
    if (std::optional<BitPattern> pattern =
            parsePattern(*text, where.type, &shape)) {
      info.pattern = *pattern;
    } else if (std::optional<SmallVector<unsigned>> labels =
                   parseLabels(*text, where.type)) {
      info.labels = std::move(*labels);
    } else if (std::optional<RuntimeValue> value =
                   parseValue(*text, where.type, &shape)) {
      return PValue::of(*value);
    } else {
      fail(loc, "invalid value " + *text + " for the argument " + name);
      return std::nullopt;
    }
  }
  if (shape.getKind() == RuntimeValue::Kind::Bits &&
      shape.getBits().getBitWidth() == 0)
    return PValue::of(shape);
  // An enumeration of one label, such as the tag of a union of one
  // constructor, holds that label.
  if (auto enumType = llvm::dyn_cast<ISA::EnumType>(where.type);
      enumType && enumType.getLabels().size() == 1)
    return PValue::of(RuntimeValue::label(0));
  inputs.push_back(std::move(info));
  return PValue::unread(inputs.size() - 1);
}

/// Returns the value of an integer argument of a root, an input with the range
/// of argumentRange.
std::optional<PValue>
Specializer::integerArgument(const ArgumentShape &argument, InputInfo info,
                             const std::string *text, Location loc) {
  auto range = argumentRange(argument, info.path, text);
  if (!range) {
    fail(loc, describeInput(info) + " " + llvm::toString(range.takeError()));
    return std::nullopt;
  }
  if (*range)
    info.range = Interval{(*range)->first, (*range)->second};
  if (info.range && isPoint(*info.range))
    return PValue::of(RuntimeValue::integer(info.range->lo));
  inputs.push_back(std::move(info));
  return PValue::unread(inputs.size() - 1);
}

/// Returns the residual type that holds every one of a set of values, or null
/// when none of them is known.
Type Specializer::unionType(ArrayRef<PValue> vals, Type type) {
  SmallVector<PValue> known;
  for (const PValue &v : vals)
    if (!v.isUnspecified())
      known.push_back(v);
  if (known.empty())
    return {};
  if (auto structType = llvm::dyn_cast<hw::StructType>(type)) {
    SmallVector<SmallVector<PValue>> elements;
    for (const PValue &v : known) {
      std::optional<SmallVector<PValue>> e = elementsOf(v, type);
      if (!e)
        return {};
      elements.push_back(std::move(*e));
    }
    SmallVector<hw::StructType::FieldInfo> fields;
    for (auto [i, field] : llvm::enumerate(structType.getElements())) {
      SmallVector<PValue> column;
      for (auto &e : elements)
        column.push_back(e[i]);
      Type t = unionType(column, field.type);
      if (!t)
        t = typeOf(PValue::of(RuntimeValue::bits(APInt(1, 0))), field.type);
      if (!t)
        return {};
      fields.push_back({field.name, t});
    }
    return hw::StructType::get(builder.getContext(), fields);
  }
  if (llvm::isa<ap::IntType>(type)) {
    std::optional<Interval> range;
    for (const PValue &v : known) {
      std::optional<Interval> r = rangeOf(v);
      if (!r) {
        fail(module.getLoc(), "output integer without a bounded range");
        return {};
      }
      range = range ? hull(*range, *r) : *r;
    }
    return builder.getIntegerType(widthOf(*range));
  }
  Type result;
  for (const PValue &v : known) {
    Type t = typeOf(v, type);
    if (!t)
      return {};
    if (result && t != result) {
      fail(module.getLoc(), "output with values of different types");
      return {};
    }
    result = t;
  }
  return result;
}

bool Specializer::finalize(Location loc) {
  if (exits.empty())
    return fail(loc, "the root has no path that ends");
  // Whether a value is the unread input of a leaf, which the pins of the leaf
  // hold for. An unread input of another leaf may have been copied there.
  auto unreadInputOf = [&](const PValue &v, const StatePath &where) {
    return v.kind == PValue::Kind::Unread &&
           inputs[v.input].global == where.global &&
           inputs[v.input].path == where.path;
  };
  auto isPinned = [&](const StatePath &where) {
    return llvm::any_of(pinned, [&](const Pinned &pin) {
      return pin.where.global == where.global && pin.where.path == where.path;
    });
  };
  // A path that leaves a pinned value changed ends with the outcome Unpinned,
  // and so does one that leaves an integer outside the range that the roots
  // assume of it.
  auto ranges = uncheckedRanges(module, machine);
  for (size_t i = 0; i < exits.size(); ++i) {
    for (const Pinned &pin : pinned) {
      if (exits[i].outcome == "Unpinned")
        break;
      PValue v = leafValue(exits[i].path, pin.where);
      if (v.isStatic()) {
        if (!equal(v.value, pin.value))
          exits[i].outcome = "Unpinned";
        continue;
      }
      PValue expected = PValue::of(pin.value);
      Type target = typeOf(v, pin.where.type);
      if (pin.value.getKind() == RuntimeValue::Kind::Int)
        if (std::optional<Interval> r = rangeOf(v))
          target = builder.getIntegerType(
              widthOf(hull(*r, point(pin.value.getInt()))));
      Value actual = materialize(exits[i].path, v, pin.where.type, target, loc);
      Value wanted =
          materialize(exits[i].path, expected, pin.where.type, target, loc);
      if (!actual || !wanted)
        return false;
      OpBuilder b = at(exits[i].path);
      Value same =
          llvm::isa<ISA::EnumType>(target)
              ? ISA::EnumEqOp::create(b, loc, actual, wanted).getResult()
              : comb::ICmpOp::create(b, loc, comb::ICmpPredicate::eq, actual,
                                     wanted)
                    .getResult();
      Block *ok = new Block(), *bad = new Block();
      function.getBody().push_back(ok);
      function.getBody().push_back(bad);
      cf::CondBranchOp::create(b, loc, same, ok, bad);
      Exit unpinned = exits[i];
      unpinned.path.insert = bad;
      unpinned.outcome = "Unpinned";
      exits[i].path.insert = ok;
      exits.push_back(std::move(unpinned));
    }
    for (const PartialPin &pin : partialPins) {
      if (exits[i].outcome == "Unpinned")
        break;
      PValue v = leafValue(exits[i].path, pin.where);
      if (unreadInputOf(v, pin.where))
        continue;
      if (v.isStatic()) {
        if (!matchesPattern(v.value, pin.pattern))
          exits[i].outcome = "Unpinned";
        continue;
      }
      // Pinned bits that are constants decide statically, and the others
      // compare at run time.
      if (v.kind == PValue::Kind::Dynamic && !v.dyn->segments.empty()) {
        bool decided = true, differs = false;
        unsigned at = 0;
        for (const Segment &segment : v.dyn->segments) {
          for (unsigned bit = 0; bit < segment.width; ++bit, ++at) {
            if (at >= pin.pattern.mask.getBitWidth() || !pin.pattern.mask[at])
              continue;
            if (!segment.constant)
              decided = false;
            else if ((*segment.constant)[bit] != pin.pattern.value[at])
              differs = true;
          }
        }
        if (differs)
          exits[i].outcome = "Unpinned";
        if (differs || decided)
          continue;
      }
      unsigned width = pin.pattern.mask.getBitWidth();
      Type target = builder.getIntegerType(width);
      Value actual = materialize(exits[i].path, v, pin.where.type, target, loc);
      if (!actual)
        return false;
      OpBuilder b = at(exits[i].path);
      Value mask = hw::ConstantOp::create(b, loc, pin.pattern.mask);
      Value wanted = hw::ConstantOp::create(b, loc, pin.pattern.value);
      Value masked = comb::AndOp::create(b, loc, actual, mask);
      Value same =
          comb::ICmpOp::create(b, loc, comb::ICmpPredicate::eq, masked, wanted);
      Block *ok = new Block(), *bad = new Block();
      function.getBody().push_back(ok);
      function.getBody().push_back(bad);
      cf::CondBranchOp::create(b, loc, same, ok, bad);
      Exit unpinned = exits[i];
      unpinned.path.insert = bad;
      unpinned.outcome = "Unpinned";
      exits[i].path.insert = ok;
      exits.push_back(std::move(unpinned));
    }
    for (const LabelPin &pin : labelPins) {
      if (exits[i].outcome == "Unpinned")
        break;
      PValue v = leafValue(exits[i].path, pin.where);
      auto allowed = [&](unsigned label) {
        return llvm::is_contained(pin.labels, label);
      };
      if (unreadInputOf(v, pin.where) ||
          (v.kind == PValue::Kind::Unread && inputs[v.input].labels &&
           llvm::all_of(*inputs[v.input].labels, allowed)))
        continue;
      if (v.isStatic()) {
        if (v.value.getKind() != RuntimeValue::Kind::Label ||
            !allowed(v.value.getLabel()))
          exits[i].outcome = "Unpinned";
        continue;
      }
      // A value whose labels are all allowed keeps the pin, and the others
      // compare with each allowed label at run time.
      if (v.kind == PValue::Kind::Dynamic && v.dyn->labels &&
          llvm::all_of(*v.dyn->labels, allowed))
        continue;
      auto enumType = llvm::cast<ISA::EnumType>(pin.where.type);
      Value actual =
          materialize(exits[i].path, v, pin.where.type, enumType, loc);
      if (!actual)
        return false;
      // A value whose labels are known compares with those it may hold that
      // the pin leaves out.
      SmallVector<unsigned> outside;
      if (v.kind == PValue::Kind::Dynamic && v.dyn->labels)
        for (unsigned label : *v.dyn->labels)
          if (!allowed(label))
            outside.push_back(label);
      OpBuilder b = at(exits[i].path);
      Value any;
      for (unsigned label : outside.empty() ? pin.labels : outside) {
        Value constant = ISA::EnumConstantOp::create(
            b, loc, enumType,
            llvm::cast<StringAttr>(enumType.getLabels()[label]));
        Value is = ISA::EnumEqOp::create(b, loc, actual, constant);
        any = any ? comb::OrOp::create(b, loc, any, is).getResult() : is;
      }
      Block *ok = new Block(), *bad = new Block();
      function.getBody().push_back(ok);
      function.getBody().push_back(bad);
      if (outside.empty())
        cf::CondBranchOp::create(b, loc, any, ok, bad);
      else
        cf::CondBranchOp::create(b, loc, any, bad, ok);
      Exit unpinned = exits[i];
      unpinned.path.insert = bad;
      unpinned.outcome = "Unpinned";
      exits[i].path.insert = ok;
      exits.push_back(std::move(unpinned));
    }
    for (const auto &[where, range] : ranges) {
      if (exits[i].outcome == "Unpinned")
        break;
      if (!exits[i].path.globals.count(where.global) || isPinned(where))
        continue;
      PValue v = leafValue(exits[i].path, where);
      if (v.isUnspecified() || unreadInputOf(v, where))
        continue;
      std::optional<Interval> r = rangeOf(v);
      if (!r)
        return fail(loc, "output integer without a bounded range");
      bool below = num::compare(r->lo, range.first) < 0;
      bool above = num::compare(r->hi, range.second) > 0;
      if (!below && !above)
        continue;
      if (num::compare(r->hi, range.first) < 0 ||
          num::compare(r->lo, range.second) > 0) {
        exits[i].outcome = "Unpinned";
        continue;
      }
      unsigned width = widthOf(hull(*r, Interval{range.first, range.second}));
      Value actual = materialize(exits[i].path, v, where.type,
                                 builder.getIntegerType(width), loc);
      if (!actual)
        return false;
      OpBuilder b = at(exits[i].path);
      auto holds = [&](comb::ICmpPredicate predicate, const APInt &bound) {
        Value c = hw::ConstantOp::create(b, loc, bound.sextOrTrunc(width));
        return comb::ICmpOp::create(b, loc, predicate, actual, c).getResult();
      };
      Value inside;
      if (below)
        inside = holds(comb::ICmpPredicate::sge, range.first);
      if (above) {
        Value under = holds(comb::ICmpPredicate::sle, range.second);
        inside = inside ? comb::AndOp::create(b, loc, inside, under).getResult()
                        : under;
      }
      Block *ok = new Block(), *bad = new Block();
      function.getBody().push_back(ok);
      function.getBody().push_back(bad);
      cf::CondBranchOp::create(b, loc, inside, ok, bad);
      Exit unpinned = exits[i];
      unpinned.path.insert = bad;
      unpinned.outcome = "Unpinned";
      exits[i].path.insert = ok;
      exits.push_back(std::move(unpinned));
    }
  }

  // Every leaf of a global that some path wrote is an output.
  SmallVector<StatePath> leaves;
  std::function<void(const PValue &, const PValue &, StatePath)> collect =
      [&](const PValue &now, const PValue &before, StatePath where) {
        if (same(now, before))
          return;
        std::optional<SmallVector<PValue>> a = elementsOf(now, where.type);
        std::optional<SmallVector<PValue>> b = elementsOf(before, where.type);
        if (a && b && a->size() == b->size()) {
          for (size_t i = 0; i < a->size(); ++i) {
            StatePath child = where;
            child.path.push_back(i);
            if (auto structType = llvm::dyn_cast<hw::StructType>(where.type))
              child.type = structType.getElements()[i].type;
            else
              child.type =
                  llvm::cast<ISA::ArrayType>(where.type).getElementType();
            collect((*a)[i], (*b)[i], child);
          }
          return;
        }
        if (isPinned(where))
          return;
        for (const StatePath &leaf : leaves)
          if (leaf.global == where.global && leaf.path == where.path)
            return;
        leaves.push_back(where);
      };
  for (Exit &exit : exits)
    for (auto &[name, value] : exit.path.globals) {
      auto global = module.lookupSymbol<var::GlobalOp>(name);
      collect(value, initialGlobal(name), {name, {}, global.getType()});
    }
  // An element of an output that is a whole array is not an output itself.
  llvm::erase_if(leaves, [&](const StatePath &leaf) {
    return llvm::any_of(leaves, [&](const StatePath &other) {
      return other.global == leaf.global &&
             other.path.size() < leaf.path.size() &&
             ArrayRef(leaf.path).take_front(other.path.size()) ==
                 ArrayRef(other.path);
    });
  });
  llvm::sort(leaves, [&](const StatePath &a, const StatePath &b) {
    return formatPath(module, a) < formatPath(module, b);
  });

  // The outcomes form an enumeration, and every exception type that ends a
  // path has a result for its payload.
  SmallVector<std::string> outcomes;
  llvm::MapVector<StringAttr, SmallVector<PValue>> payloads;
  for (Exit &exit : exits) {
    if (!llvm::is_contained(outcomes, exit.outcome))
      outcomes.push_back(exit.outcome);
    if (exit.payload && exit.outcome != "Unpinned")
      payloads[exit.exceptionType].push_back(*exit.payload);
  }
  llvm::sort(outcomes);
  SmallVector<Attribute> labels;
  for (const std::string &o : outcomes)
    labels.push_back(builder.getStringAttr(o));
  auto outcomeType =
      ISA::EnumType::get(builder.getContext(), builder.getStringAttr("Outcome"),
                         builder.getArrayAttr(labels));
  SmallVector<Type> resultTypes{outcomeType};
  SmallVector<std::string> resultNames{"outcome"};
  SmallVector<std::pair<StringAttr, Type>> payloadTypes;
  for (auto &[type, vals] : payloads) {
    auto decl = module.lookupSymbol<ISA::ExceptionTypeOp>(type);
    Type t = unionType(vals, decl.getPayload());
    if (!t)
      return fail(loc, "payload of " + type.str() + " has no residual type");
    payloadTypes.push_back({type, t});
    resultTypes.push_back(t);
    resultNames.push_back("payload:" + type.str());
  }
  SmallVector<std::pair<StatePath, Type>> outputs;
  for (const StatePath &leaf : leaves) {
    SmallVector<PValue> vals;
    for (Exit &exit : exits)
      vals.push_back(leafValue(exit.path, leaf));
    Type t = unionType(vals, leaf.type);
    if (failed)
      return false;
    if (!t)
      continue;
    outputs.push_back({leaf, t});
    resultTypes.push_back(t);
    resultNames.push_back("global:" + formatPath(module, leaf));
  }
  // Each scalar leaf of the result of a root that takes arguments is an
  // output, which the paths that do not return leave unspecified.
  struct ResultLeaf {
    SmallVector<unsigned> path;
    Type type;
    Type residual;
  };
  SmallVector<ResultLeaf> resultLeaves;
  // The range of each integer leaf of the result, by the index of its output.
  DenseMap<unsigned, Interval> resultRanges;
  auto resultLeaf = [&](const Exit &exit, ArrayRef<unsigned> path) {
    if (exit.results.empty())
      return PValue::of(RuntimeValue());
    PValue v = exit.results.front();
    Type type = source.getResultTypes().front();
    for (unsigned index : path) {
      std::optional<SmallVector<PValue>> elements = elementsOf(v, type);
      if (!elements || index >= elements->size())
        return PValue::of(RuntimeValue());
      v = (*elements)[index];
      type = llvm::cast<hw::StructType>(type).getElements()[index].type;
    }
    return v;
  };
  if (typedRoot && source.getNumResults() == 1) {
    Type resultType = source.getResultTypes().front();
    std::function<void(Type, SmallVector<unsigned>)> walk =
        [&](Type type, SmallVector<unsigned> path) {
          if (auto structType = llvm::dyn_cast<hw::StructType>(type)) {
            for (auto [i, field] : llvm::enumerate(structType.getElements())) {
              SmallVector<unsigned> child = path;
              child.push_back(i);
              walk(field.type, child);
            }
            return;
          }
          SmallVector<PValue> vals;
          for (Exit &exit : exits)
            vals.push_back(resultLeaf(exit, path));
          std::string fields = formatFields(resultType, path);
          std::string name =
              fields.empty() ? "result" : "result:" + fields.substr(1);
          Type t = unionType(vals, type);
          if (failed)
            return;
          // A leaf that no exit defines, or that holds no bits, is not an
          // output.
          if (!t) {
            if (llvm::any_of(vals, [](const PValue &v) {
                  if (v.isStatic() &&
                      v.value.getKind() == RuntimeValue::Kind::Bits &&
                      v.value.getBits().getBitWidth() == 0)
                    return false;
                  return !v.isUnspecified();
                }))
              fail(loc, "the output " + name + " of root " +
                            function.getSymName() +
                            " has no residual form");
            return;
          }
          if (llvm::isa<ap::IntType>(type)) {
            std::optional<Interval> range;
            for (const PValue &v : vals)
              if (!v.isUnspecified()) {
                Interval r = *rangeOf(v);
                range = range ? hull(*range, r) : r;
              }
            resultRanges[resultTypes.size()] = *range;
          }
          resultTypes.push_back(t);
          resultNames.push_back(name);
          resultLeaves.push_back({path, type, t});
        };
    walk(resultType, {});
    if (failed)
      return false;
  }

  Block *exitBlock = new Block();
  function.getBody().push_back(exitBlock);
  for (Type t : resultTypes)
    exitBlock->addArgument(t, loc);
  for (Exit &exit : exits) {
    Path &p = exit.path;
    SmallVector<Value> args;
    OpBuilder b = at(p);
    args.push_back(ISA::EnumConstantOp::create(b, loc, outcomeType,
                                               b.getStringAttr(exit.outcome)));
    for (auto &[type, t] : payloadTypes) {
      if (exit.payload && exit.exceptionType == type &&
          exit.outcome != "Unpinned") {
        auto decl = module.lookupSymbol<ISA::ExceptionTypeOp>(type);
        Value v = materialize(p, *exit.payload, decl.getPayload(), t, loc);
        if (!v)
          return false;
        args.push_back(v);
      } else {
        OpBuilder pb = at(p);
        args.push_back(ub::PoisonOp::create(pb, loc, t));
      }
    }
    for (auto &[leaf, t] : outputs) {
      Value v = materialize(p, leafValue(p, leaf), leaf.type, t, loc);
      if (!v)
        return false;
      args.push_back(v);
    }
    for (const ResultLeaf &leaf : resultLeaves) {
      if (exit.results.empty()) {
        OpBuilder pb = at(p);
        args.push_back(ub::PoisonOp::create(pb, loc, leaf.residual));
        continue;
      }
      Value v = materialize(p, resultLeaf(exit, leaf.path), leaf.type,
                            leaf.residual, loc);
      if (!v)
        return false;
      args.push_back(v);
    }
    OpBuilder bb = at(p);
    cf::BranchOp::create(bb, loc, exitBlock, args);
  }
  OpBuilder eb = OpBuilder::atBlockEnd(exitBlock);
  func::ReturnOp::create(eb, loc, exitBlock->getArguments());

  // An element of an input that is a whole array reads that array.
  SmallVector<unsigned> erased;
  for (InputInfo &child : inputs) {
    if (!child.argument || !child.parent)
      continue;
    Value whole = inputs[*child.parent].argument;
    auto array = whole ? llvm::dyn_cast<hw::ArrayType>(whole.getType())
                       : hw::ArrayType();
    if (!array)
      continue;
    OpBuilder b = OpBuilder::atBlockBegin(entry);
    Value i = hw::ConstantOp::create(
        b, loc, APInt(indexWidth(array.getNumElements()), child.path.back()));
    Value element = hw::ArrayGetOp::create(b, loc, whole, i);
    child.argument.replaceAllUsesWith(element);
    erased.push_back(llvm::cast<BlockArgument>(child.argument).getArgNumber());
  }
  llvm::sort(erased, std::greater<unsigned>());
  for (unsigned i : erased) {
    entry->eraseArgument(i);
    argNames.erase(argNames.begin() + i);
    argRanges.erase(argRanges.begin() + i);
    argLabels.erase(argLabels.begin() + i);
  }

  SmallVector<Type> argTypes(entry->getArgumentTypes());
  function.setFunctionType(builder.getFunctionType(argTypes, resultTypes));
  for (unsigned i = 0; i < argTypes.size(); ++i) {
    function.setArgAttr(i, "isa.input", builder.getStringAttr(argNames[i]));
    if (argRanges[i])
      function.setArgAttr(
          i, "isa.range",
          builder.getArrayAttr(
              {ap::IntAttr::get(builder.getContext(), argRanges[i]->lo),
               ap::IntAttr::get(builder.getContext(), argRanges[i]->hi)}));
    if (argLabels[i]) {
      auto enumType = llvm::cast<ISA::EnumType>(argTypes[i]);
      SmallVector<Attribute> names;
      for (unsigned label : *argLabels[i])
        names.push_back(enumType.getLabels()[label]);
      function.setArgAttr(i, "isa.labels", builder.getArrayAttr(names));
    }
  }
  for (unsigned i = 0; i < resultTypes.size(); ++i)
    function.setResultAttr(i, "isa.output",
                           builder.getStringAttr(resultNames[i]));
  for (auto [i, range] : resultRanges)
    function.setResultAttr(
        i, "isa.range",
        builder.getArrayAttr({ap::IntAttr::get(builder.getContext(), range.lo),
                              ap::IntAttr::get(builder.getContext(), range.hi)}));
  // An element of an array records the length of the array, which a backend
  // needs to model the array as a whole.
  auto length = [&](StringRef name) -> std::optional<uint64_t> {
    if (!name.consume_front("global:") || !name.ends_with("]"))
      return std::nullopt;
    std::optional<StatePath> where = resolvePath(module, name);
    Cell *cell = where ? machine.getGlobal(where->global) : nullptr;
    if (!cell)
      return std::nullopt;
    RuntimeValue v = cell->value;
    for (unsigned index : ArrayRef(where->path).drop_back()) {
      if (v.getKind() != RuntimeValue::Kind::Aggregate ||
          index >= v.getElements().size())
        return std::nullopt;
      v = v.getElements()[index];
    }
    if (v.getKind() != RuntimeValue::Kind::Aggregate)
      return std::nullopt;
    return v.getElements().size();
  };
  for (unsigned i = 0; i < argTypes.size(); ++i)
    if (std::optional<uint64_t> n = length(argNames[i]))
      function.setArgAttr(i, "isa.length", builder.getI64IntegerAttr(*n));
  for (unsigned i = 0; i < resultTypes.size(); ++i)
    if (std::optional<uint64_t> n = length(resultNames[i]))
      function.setResultAttr(i, "isa.length", builder.getI64IntegerAttr(*n));
  if (!encoding.empty())
    function->setAttr("isa.encoding", builder.getStringAttr(encoding));
  if (!exclude.empty())
    function->setAttr("isa.exclude", builder.getStrArrayAttr(exclude));
  if (fixedUsed)
    function->setAttr("isa.fixed", builder.getUnitAttr());
  if (typedRoot)
    function->setAttr("isa.typed", builder.getUnitAttr());
  return true;
}

/// Returns the residual type of an input that a model holds in one field, or
/// null.
Type Specializer::declaredType(unsigned id) {
  if (!llvm::isa<ISA::ArrayType>(inputs[id].type))
    return typeOf(PValue::unread(id), inputs[id].type);
  if (inputs[id].initial.getKind() != RuntimeValue::Kind::Aggregate)
    return {};
  size_t length = inputs[id].initial.getElements().size();
  Type element;
  for (size_t i = 0; i < length; ++i) {
    unsigned child = childInput(id, i);
    if (llvm::isa<hw::StructType, ISA::ArrayType>(inputs[child].type))
      return {};
    Type t = typeOf(PValue::unread(child), inputs[child].type);
    if (!t || (element && t != element))
      return {};
    element = t;
  }
  return element ? hw::ArrayType::get(element, length) : Type();
}

/// Adds the leaves of an input that no pin decides to the declared state.
bool Specializer::declareInput(unsigned id, SmallVectorImpl<Attribute> &state) {
  for (const Pinned &pin : pinned)
    if (pin.where.global == inputs[id].global &&
        pin.where.path == inputs[id].path)
      return true;
  if (auto structType = llvm::dyn_cast<hw::StructType>(inputs[id].type)) {
    for (unsigned i = 0, e = structType.getElements().size(); i < e; ++i)
      if (!declareInput(childInput(id, i), state))
        return false;
    return true;
  }
  const RuntimeValue &initial = inputs[id].initial;
  if (initial.getKind() == RuntimeValue::Kind::Bits &&
      initial.getBits().getBitWidth() == 0)
    return true;
  std::string path =
      formatPath(module, {inputs[id].global, inputs[id].path, inputs[id].type});
  Type type = declaredType(id);
  if (!type) {
    err << "specialization error: the state path " << path
        << " has no residual type\n";
    return false;
  }
  NamedAttrList entry;
  entry.set("path", builder.getStringAttr(path));
  entry.set("type", TypeAttr::get(type));
  if (const std::optional<Interval> &range = inputs[id].range)
    entry.set("range",
              builder.getArrayAttr(
                  {ap::IntAttr::get(builder.getContext(), range->lo),
                   ap::IntAttr::get(builder.getContext(), range->hi)}));
  Attribute dictionary = entry.getDictionary(builder.getContext());
  if (!llvm::is_contained(state, dictionary))
    state.push_back(dictionary);
  return true;
}

/// Records the state that the configuration declares in the isa.state of the
/// residual module.
bool Specializer::declareState() {
  if (config.state.empty())
    return true;
  SmallVector<Attribute> state;
  for (const std::string &path : config.state) {
    std::optional<StatePath> where = resolvePath(module, path);
    if (!where || StringRef(path).contains('[') ||
        module.lookupSymbol<var::GlobalOp>(where->global).getKind() !=
            var::GlobalKind::var) {
      err << "specialization error: the state path " << path
          << " is not a mutable global or a part of one\n";
      return false;
    }
    // The shape of a global may need an implementation choice that the
    // configuration leaves open.
    initialGlobal(where->global);
    if (failed)
      return false;
    unsigned id = rootInput(where->global);
    for (unsigned index : where->path)
      id = childInput(id, index);
    if (!declareInput(id, state))
      return false;
  }
  residual->setAttr("isa.state", builder.getArrayAttr(state));
  return true;
}

OwningOpRef<ModuleOp> Specializer::run() {
  // The pinned state holds from the start, so that the initializers of other
  // globals observe it.
  SmallVector<std::tuple<StatePath, RuntimeValue, std::string>> early;
  for (auto &[path, text] : config.pinned)
    if (std::optional<StatePath> where = resolvePath(module, path))
      if (std::optional<RuntimeValue> value = parseValue(text, where->type))
        early.push_back({*where, *value, path});
  std::string invalid, undecided;
  machine.setGlobalHook([&](StringAttr name) {
    auto it = undecidedGlobals.find(name);
    if (it != undecidedGlobals.end())
      undecided = it->second;
  });
  machine.setCallHook(
      [&](StringRef callee, ArrayRef<RuntimeValue> values,
          Operation *) -> std::optional<SmallVector<RuntimeValue>> {
        return configuredValue(config, symbols.lookup<func::FuncOp>(callee),
                               values, &undecided);
      });
  auto settle = [&](StringAttr global, RuntimeValue &value) {
    // A pin of the whole global decides it.
    std::string reason = std::exchange(undecided, "");
    if (!reason.empty() && llvm::none_of(early, [&](auto &pin) {
          return std::get<0>(pin).global == global &&
                 std::get<0>(pin).path.empty();
        }))
      undecidedGlobals[global] = reason;
    Type type = module.lookupSymbol<var::GlobalOp>(global).getType();
    for (auto &[where, pin, path] : early)
      if (where.global == global) {
        if (!fitsLeaf(value, where.path, pin) && invalid.empty())
          invalid = path;
        value = withPinnedLeaf(value, type, where.path, pin);
      }
  };
  bool initialized = machine.initialize(settle);
  machine.setCallHook(nullptr);
  machine.setGlobalHook(nullptr);
  if (!invalid.empty()) {
    err << "specialization error: invalid value for " << invalid << "\n";
    return nullptr;
  }
  if (!initialized) {
    err << "specialization error: the global initializers failed\n";
    return nullptr;
  }
  // Whether a leaf belongs to a mutable global and lies outside any array.
  auto mutableOutsideArray = [&](const StatePath &where) {
    auto op = module.lookupSymbol<var::GlobalOp>(where.global);
    Type type = op.getType();
    for (unsigned index : where.path) {
      if (llvm::isa<ISA::ArrayType>(type))
        return false;
      type = llvm::cast<hw::StructType>(type).getElements()[index].type;
    }
    return op.getKind() == var::GlobalKind::var;
  };
  for (auto &[path, text] : config.pinned) {
    std::optional<StatePath> where = resolvePath(module, path);
    if (!where) {
      err << "specialization error: unknown pinned path " << path << "\n";
      return nullptr;
    }
    RuntimeValue like;
    if (Cell *cell = machine.getGlobal(where->global)) {
      like = cell->value;
      for (unsigned index : where->path)
        like = like.getKind() == RuntimeValue::Kind::Aggregate &&
                       index < like.getElements().size()
                   ? like.getElements()[index]
                   : RuntimeValue();
    }
    // A value with free bits pins the other bits of an input, so that reads
    // of the input see them as constants. The input is a bitvector of a
    // mutable global outside any array, since an array read whole does not
    // see the pinned bits of its elements.
    if (std::optional<BitPattern> pattern =
            parsePattern(text, where->type, &like)) {
      if (!mutableOutsideArray(*where) ||
          like.getKind() != RuntimeValue::Kind::Bits) {
        err << "specialization error: invalid value " << text << " for " << path
            << "\n";
        return nullptr;
      }
      partialPins.push_back({*where, *pattern});
      continue;
    }
    // A value of several labels pins an enumeration input to one of them, so
    // that reads of the input hold one of those labels. The input is an
    // enumeration of a mutable global outside any array.
    if (std::optional<SmallVector<unsigned>> labels =
            parseLabels(text, where->type)) {
      if (!mutableOutsideArray(*where)) {
        err << "specialization error: invalid value " << text << " for " << path
            << "\n";
        return nullptr;
      }
      labelPins.push_back({*where, std::move(*labels)});
      continue;
    }
    std::optional<RuntimeValue> value = parseValue(text, where->type, &like);
    if (!value) {
      err << "specialization error: invalid value " << text << " for " << path
          << "\n";
      return nullptr;
    }
    pinned.push_back({*where, *value});
  }
  residual = ModuleOp::create(module.getLoc());
  if (Attribute frontend = module->getAttr("isa.frontend"))
    residual->setAttr("isa.frontend", frontend);
  ISA::setStage(residual, ISA::Stage::Static);
  OwningOpRef<ModuleOp> owned(residual);
  // The backends know the machine that the pins describe.
  if (!config.pinned.empty()) {
    NamedAttrList pins;
    for (auto &[path, text] : config.pinned)
      pins.set(path, builder.getStringAttr(text));
    residual->setAttr("isa.pinned", pins.getDictionary(builder.getContext()));
  }
  if (!declareState())
    return nullptr;
  unsigned leftOut = 0;
  for (const Root &root : config.roots) {
    if (specializeRoot(root))
      continue;
    if (!options.keepGoing)
      return nullptr;
    err << "specialization error: the root " << root.name << " is left out\n";
    if (function)
      function.erase();
    function = nullptr;
    failed = false;
    active = nullptr;
    splitRequest.reset();
    ++leftOut;
  }
  if (leftOut)
    err << "specialization error: " << leftOut << " of " << config.roots.size()
        << " roots are left out\n";
  return owned;
}

//===----------------------------------------------------------------------===//
// Entry points
//===----------------------------------------------------------------------===//

LogicalResult isakit::spec::prepareModule(ModuleOp module,
                                          const Config &config) {
  // Each call of a replaced function calls its replacement, which has the
  // same signature, in the specialization and in the checks alike. The calls
  // in the replacement itself call the replaced function, so that a
  // replacement may wrap it.
  for (const auto &[from, to] : config.replaced) {
    SmallVector<func::FuncOp> sources, targets;
    for (auto func : module.getOps<func::FuncOp>()) {
      if (baseName(func.getSymName()) == from)
        sources.push_back(func);
      if (baseName(func.getSymName()) == to)
        targets.push_back(func);
    }
    if (sources.empty())
      return emitError(module.getLoc(),
                       "the replaced function " + from + " does not exist");
    if (targets.size() != 1)
      return emitError(module.getLoc(), "the replacement " + to +
                                            " does not name " + "one function");
    func::FuncOp target = targets.front();
    for (func::FuncOp source : sources) {
      bool same = source.getFunctionType() == target.getFunctionType();
      for (unsigned i = 0; same && i < source.getNumArguments(); ++i)
        same = source.getArgAttr(i, "isa.parameter") ==
               target.getArgAttr(i, "isa.parameter");
      if (!same)
        return emitError(module.getLoc(),
                         "the replacement " + to +
                             " does not have the signature of " + from);
      for (Operation &op : module.getBody()->getOperations())
        if (&op != target.getOperation() &&
            failed(SymbolTable::replaceAllSymbolUses(
                source.getSymNameAttr(), target.getSymNameAttr(), &op)))
          return failure();
    }
  }
  llvm::DenseSet<Operation *> roots;
  for (const Root &root : config.roots)
    if (func::FuncOp func = lookupFunction(module, root.function))
      roots.insert(func);
  for (auto func : module.getOps<func::FuncOp>()) {
    bool keep = roots.contains(func);
    if (!keep && !func.isPrivate() && !func.isExternal())
      func.setPrivate();
  }
  PassManager pm(module.getContext());
  pm.addPass(createSymbolDCEPass());
  pm.addPass(createMem2Reg());
  return pm.run(module);
}

OwningOpRef<ModuleOp> isakit::spec::specialize(ModuleOp module,
                                               const Config &config,
                                               const EvaluatorOptions &options,
                                               llvm::raw_ostream &err) {
  if (ISA::getStage(module) == ISA::Stage::Static) {
    err << "specialization error: the module is static IR\n";
    return nullptr;
  }
  OwningOpRef<ModuleOp> result;
  // Deep recursion over nested dynamic branches needs a large stack.
  llvm::thread worker(std::optional<unsigned>(1u << 30), [&] {
    Specializer specializer(module, config, options, err);
    result = specializer.run();
  });
  worker.join();
  if (!result)
    return nullptr;
  if (failed(verify(*result))) {
    err << "specialization error: the static IR does not verify\n";
    return nullptr;
  }
  return result;
}
