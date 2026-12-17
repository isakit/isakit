//===- PartialEvaluator.cpp - Specialization to static IR -----------------===//
//
// The partial evaluator walks the dynamic IR of a root with values that are
// static, dynamic, or partially static, and builds the residual function as
// it goes. Static operations are evaluated by the interpreter. A path holds
// the frames of the unfolded calls, the current values of the globals it
// touched, and the residual block it appends to. At a dynamic branch the path
// is copied, each copy runs to the immediate postdominator of the branch, and
// the copies that reach the same point are merged with block arguments.
//
//===----------------------------------------------------------------------===//

#include "isakit/Specialize/PartialEvaluator.h"
#include "Configured.h"
#include "isakit/Dialect/AP/AP.h"
#include "isakit/Dialect/AP/Arith.h"
#include "isakit/Dialect/ISA/ISA.h"
#include "isakit/Dialect/Var/Var.h"

#include "circt/Dialect/Comb/CombOps.h"
#include "circt/Dialect/HW/HWOps.h"
#include "mlir/Analysis/Liveness.h"
#include "mlir/Dialect/Arith/IR/Arith.h"
#include "mlir/Dialect/ControlFlow/IR/ControlFlowOps.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "mlir/Dialect/UB/IR/UBOps.h"
#include "mlir/IR/Dominance.h"
#include "mlir/IR/SymbolTable.h"
#include "mlir/IR/Verifier.h"
#include "mlir/Interfaces/SideEffectInterfaces.h"
#include "mlir/Pass/PassManager.h"
#include "mlir/Transforms/Passes.h"
#include "llvm/ADT/MapVector.h"
#include "llvm/ADT/TypeSwitch.h"
#include "llvm/Support/thread.h"

using namespace mlir;
using namespace isakit::spec;
namespace ap = isakit::ap;
namespace num = isakit::ap::num;
namespace var = isakit::var;
namespace ISA = isakit::isa;
namespace comb = circt::comb;
namespace hw = circt::hw;
using llvm::APInt;

//===----------------------------------------------------------------------===//
// Partially static values
//===----------------------------------------------------------------------===//

namespace {

/// An inclusive range of integers.
struct Interval {
  APInt lo, hi;
};

Interval point(const APInt &v) { return {v, v}; }

APInt minOf(const APInt &a, const APInt &b) {
  return num::compare(a, b) <= 0 ? a : b;
}

APInt maxOf(const APInt &a, const APInt &b) {
  return num::compare(a, b) >= 0 ? a : b;
}

Interval hull(const Interval &a, const Interval &b) {
  return {minOf(a.lo, b.lo), maxOf(a.hi, b.hi)};
}

/// Returns the interval spanning a set of values.
Interval span(ArrayRef<APInt> values) {
  Interval r = point(values.front());
  for (const APInt &v : values.drop_front())
    r = hull(r, point(v));
  return r;
}

/// Returns the width of the smallest signed integer type covering a range,
/// with at least two bits so that integers stay apart from booleans.
unsigned widthOf(const Interval &r) {
  return std::max({2u, r.lo.getSignificantBits(), r.hi.getSignificantBits()});
}

bool isPoint(const Interval &r) { return num::compare(r.lo, r.hi) == 0; }

/// A run of bits of a partially static bitvector.
struct Segment {
  unsigned width = 0;
  std::optional<APInt> constant;
  Value residual;
  unsigned low = 0;
};

/// What the residual code knows about a dynamic scalar.
struct Dyn {
  /// The residual value of an integer, boolean, or enumeration label.
  Value residual;
  /// The range of an integer.
  std::optional<Interval> range;
  /// The bits of a bitvector, least significant first.
  SmallVector<Segment> segments;
};

class PValue {
public:
  enum class Kind { Static, Dynamic, Aggregate, Exception, Unread, Global };

  static PValue of(RuntimeValue v) {
    PValue p;
    p.value = std::move(v);
    return p;
  }
  static PValue dynamic(Dyn d) {
    PValue p;
    p.kind = Kind::Dynamic;
    p.dyn = std::make_shared<const Dyn>(std::move(d));
    return p;
  }
  static PValue aggregate(std::vector<PValue> elements) {
    if (llvm::all_of(elements, [](const PValue &e) {
          return e.isStatic() && !e.fixed;
        })) {
      Elements values;
      for (PValue &e : elements)
        values.push_back(e.value);
      return of(RuntimeValue::aggregate(std::move(values)));
    }
    PValue p;
    p.kind = Kind::Aggregate;
    p.elements =
        std::make_shared<const std::vector<PValue>>(std::move(elements));
    return p;
  }
  static PValue exception(StringAttr type, PValue payload) {
    if (payload.isStatic())
      return of(RuntimeValue::exception(type, payload.value));
    PValue p;
    p.kind = Kind::Exception;
    p.name = type;
    p.payload = std::make_shared<const PValue>(std::move(payload));
    return p;
  }
  static PValue unread(unsigned input) {
    PValue p;
    p.kind = Kind::Unread;
    p.input = input;
    return p;
  }
  static PValue global(StringAttr name) {
    PValue p;
    p.kind = Kind::Global;
    p.name = name;
    return p;
  }

  bool isStatic() const { return kind == Kind::Static; }
  bool isUnspecified() const { return isStatic() && value.isUnspecified(); }

  /// Returns a static value that the residual value `origin` equals on the
  /// path holding it.
  PValue from(Value residual) const {
    PValue p = *this;
    p.origin = residual;
    return p;
  }

  Kind kind = Kind::Static;
  RuntimeValue value;
  /// A residual value equal to a static value.
  Value origin;
  /// Whether a value depends on an ARBITRARY integer without a range, which
  /// the evaluator fixes to zero. It may be data but may not decide control
  /// flow or a shape.
  bool fixed = false;
  std::shared_ptr<const Dyn> dyn;
  std::shared_ptr<const std::vector<PValue>> elements;
  std::shared_ptr<const PValue> payload;
  StringAttr name;
  unsigned input = 0;
};

bool sameSegments(const Dyn &a, const Dyn &b) {
  if (a.segments.size() != b.segments.size())
    return false;
  for (auto [x, y] : llvm::zip(a.segments, b.segments)) {
    if (x.width != y.width || x.residual != y.residual || x.low != y.low ||
        x.constant.has_value() != y.constant.has_value())
      return false;
    if (x.constant && *x.constant != *y.constant)
      return false;
  }
  return true;
}

/// Returns whether two values are the same value.
bool same(const PValue &a, const PValue &b) {
  if (a.kind != b.kind)
    return false;
  switch (a.kind) {
  case PValue::Kind::Static:
    return equal(a.value, b.value);
  case PValue::Kind::Dynamic:
    if (a.dyn == b.dyn)
      return true;
    if (!a.dyn->segments.empty() || !b.dyn->segments.empty())
      return sameSegments(*a.dyn, *b.dyn);
    if (a.dyn->residual != b.dyn->residual)
      return false;
    if (a.dyn->range.has_value() != b.dyn->range.has_value())
      return false;
    return !a.dyn->range ||
           (num::compare(a.dyn->range->lo, b.dyn->range->lo) == 0 &&
            num::compare(a.dyn->range->hi, b.dyn->range->hi) == 0);
  case PValue::Kind::Aggregate:
    return llvm::equal(*a.elements, *b.elements, same);
  case PValue::Kind::Exception:
    return a.name == b.name && same(*a.payload, *b.payload);
  case PValue::Kind::Unread:
    return a.input == b.input;
  case PValue::Kind::Global:
    return a.name == b.name;
  }
  return false;
}

/// Returns whether a value is a whole array in the residual code.
bool isWhole(const PValue &v) {
  return v.kind == PValue::Kind::Dynamic && v.dyn->residual &&
         llvm::isa<hw::ArrayType>(v.dyn->residual.getType());
}

/// Returns whether an operand of an operation selects a value or decides a
/// shape, which a fixed choice may not.
bool decidesShape(Operation &op, unsigned operand) {
  if (isa<arith::SelectOp, ISA::ArrayFillOp>(op))
    return operand == 0;
  if (isa<ap::BitsExtractOp, ap::IntExtractOp, ap::BitsZExtOp, ap::BitsSExtOp,
          ap::BitsReplicateOp, ISA::ArrayGetOp, ISA::ArraySetOp>(op))
    return operand >= 1;
  if (isa<ap::BitsInsertOp>(op))
    return operand == 1;
  return false;
}

/// Returns the width of the index of an array of a length.
unsigned indexWidth(uint64_t length) { return llvm::Log2_64_Ceil(length); }

unsigned bitsWidth(const Dyn &d) {
  unsigned width = 0;
  for (const Segment &s : d.segments)
    width += s.width;
  return width;
}

//===----------------------------------------------------------------------===//
// Paths
//===----------------------------------------------------------------------===//

struct Frame {
  func::FuncOp func;
  DenseMap<Value, PValue> values;
  Block::iterator ip;
  /// The call or invoke waiting for the frame above.
  Operation *pending = nullptr;
};

struct Path {
  SmallVector<std::shared_ptr<Frame>> frames;
  /// The values of the globals the path touched.
  llvm::MapVector<StringAttr, PValue> globals;
  Block *insert = nullptr;
  /// The residual conditions the path assumes, with their values.
  std::vector<std::pair<Value, bool>> facts;
};

/// A path that ended the root.
struct Exit {
  Path path;
  std::string outcome;
  StringAttr exceptionType;
  std::optional<PValue> payload;
};

/// A global, or an element of one, whose initial value the root reads.
struct InputInfo {
  StringAttr global;
  SmallVector<unsigned> path;
  Type type;
  RuntimeValue initial;
  std::optional<Interval> range;
  Value argument;
  DenseMap<unsigned, unsigned> children;
  /// The input this input is an element of.
  std::optional<unsigned> parent;
};

struct Pinned {
  StatePath where;
  RuntimeValue value;
};

enum class Step { Continue, Terminated, Failed, Split };

//===----------------------------------------------------------------------===//
// The specializer
//===----------------------------------------------------------------------===//

class Specializer {
public:
  Specializer(ModuleOp module, const Config &config,
              const EvaluatorOptions &options, llvm::raw_ostream &err)
      : module(module), config(config), options(options), err(err),
        symbols(module), machine(module, options, llvm::nulls(), err),
        builder(module.getContext()) {}

  OwningOpRef<ModuleOp> run();

private:
  ModuleOp module;
  const Config &config;
  const EvaluatorOptions &options;
  llvm::raw_ostream &err;
  SymbolTable symbols;
  Machine machine;
  OpBuilder builder;
  ModuleOp residual;
  bool failed = false;
  uint64_t steps = 0;
  /// The path whose operation is being evaluated, for error messages.
  const Path *active = nullptr;
  std::vector<Pinned> pinned;
  DenseMap<Operation *, std::unique_ptr<PostDominanceInfo>> postDominance;
  DenseMap<Operation *, std::unique_ptr<Liveness>> liveness;

  // The state of the root being specialized.
  func::FuncOp function;
  Block *entry = nullptr;
  SmallVector<std::string> argNames;
  SmallVector<std::optional<Interval>> argRanges;
  std::vector<InputInfo> inputs;
  DenseMap<StringAttr, unsigned> rootInputs;
  llvm::StringMap<Value> choices;
  DenseMap<StringAttr, PValue> initialGlobals;
  std::vector<Exit> exits;
  /// The encoding pattern of the root, with x for free bits.
  std::string encoding;
  /// Whether the residual code holds a value of a fixed choice.
  bool fixedUsed = false;
  /// The slices of function arguments, created once at the start of the
  /// function so that values depending on the same bits share them.
  DenseMap<std::tuple<Value, unsigned, unsigned>, Value> argSlices;
  SmallVector<std::pair<size_t, Operation *>> activeBranches;
  /// A dynamic integer that an operation needs as a static width, which the
  /// path is split on.
  std::optional<std::pair<Value, Interval>> splitRequest;

  bool fail(Location loc, const Twine &message);
  bool specializeRoot(const Root &root);
  bool finalize(Location loc);

  // Paths.
  Frame &top(Path &p);
  PValue get(Path &p, Value v);
  void set(Path &p, Value v, PValue value);
  void enter(Path &p, Block *block, ArrayRef<PValue> args);
  SmallVector<PValue> values(Path &p, ValueRange range);
  SmallVector<Path> runPath(Path p, Operation *stop, size_t depth);
  Step step(Path &p, Operation &op);
  Step call(Path &p, Operation &op, StringRef callee, SmallVector<PValue> args);
  Step unwind(Path &p, PValue exception, Location loc);
  void exitWith(Path &p, std::string outcome);
  Block *postDominator(func::FuncOp func, Block *block);
  void refine(Path &p, Value condition, bool taken);
  SmallVector<Path> mergePaths(SmallVector<Path> paths);
  SmallVector<Path> continueMerged(SmallVector<Path> arrived, Operation *stop,
                                   size_t depth);
  bool isLive(Value v, Operation *at);
  Operation *positionOf(Frame &frame);
  bool compatible(const PValue &a, const PValue &b, Type type);
  std::optional<Path> mergeCluster(ArrayRef<Path *> paths, Location loc);
  std::optional<PValue> mergeValues(ArrayRef<Path *> paths,
                                    ArrayRef<PValue> vals, Type type,
                                    Block *join,
                                    std::vector<SmallVector<Value>> &incoming,
                                    Location loc);
  std::optional<PValue> mergeValuesOf(ArrayRef<Path *> paths,
                                      ArrayRef<PValue> vals, Type type,
                                      Block *join,
                                      std::vector<SmallVector<Value>> &incoming,
                                      Location loc);

  // State.
  unsigned rootInput(StringAttr global);
  unsigned childInput(unsigned id, unsigned index);
  PValue initialGlobal(StringAttr name);
  PValue readGlobal(Path &p, StringAttr name);
  std::optional<SmallVector<PValue>> elementsOf(const PValue &v, Type type);
  PValue withLeaf(const PValue &base, ArrayRef<unsigned> path, Type type,
                  const PValue &leaf);
  PValue leafValue(Path &p, const StatePath &where);
  Value argument(unsigned input, Location loc);
  Value wholeArgument(unsigned input, Location loc);
  std::optional<unsigned> arrayInput(ArrayRef<PValue> elements);
  Value arrayIndex(Path &p, const PValue &index, Interval range,
                   uint64_t length, Location loc);
  PValue elementValue(Path &p, Value residual, Type type);
  Value addArgument(Type type, std::string name, std::optional<Interval> range,
                    Location loc);

  // Residual code.
  OpBuilder at(Path &p) { return OpBuilder::atBlockEnd(p.insert); }
  Value constant(Path &p, const APInt &v, Location loc);
  Value slice(Path &p, Value residual, unsigned low, unsigned width,
              Location loc);
  Type typeOf(const PValue &v, Type type);
  Value materialize(Path &p, const PValue &v, Type type, Type target,
                    Location loc);
  PValue scalar(Path &p, const PValue &v, Type type, Location loc);
  std::optional<Interval> rangeOf(const PValue &v);
  Value intAt(Path &p, const PValue &v, unsigned width, Location loc);
  PValue intValue(Value residual, Interval range);
  PValue bitsValue(SmallVector<Segment> segments);
  PValue bitsOf(Path &p, Value residual);
  std::optional<SmallVector<Segment>> segmentsOf(Path &p, const PValue &v,
                                                 Location loc);
  PValue select(Path &p, Value condition, const PValue &t, const PValue &f,
                Type type, Location loc);
  bool dynamicOp(Path &p, Operation &op, SmallVector<PValue> &operands);
  bool needStatic(Path &p, Operation &op, unsigned operand, const PValue &v,
                  StringRef what = "width");
  SmallVector<Path> split(Path p, Operation &op, Operation *stop, size_t depth);
  void substitute(Path &p, const DenseMap<Value, RuntimeValue> &assignment);
  std::optional<RuntimeValue>
  evaluateResidual(Value v, const DenseMap<Value, RuntimeValue> &assignment,
                   DenseMap<Value, std::optional<RuntimeValue>> &memo);
  void collectSources(Value v, llvm::SetVector<Value> &sources, bool &closed,
                      DenseSet<Value> &seen);
  bool infeasible(Path &p, Operation &op, ArrayRef<PValue> operands);
  bool arbitrary(Path &p, ISA::ArbitraryOp op);
  std::optional<PValue> arbitraryValue(Path &p, Type type,
                                       ArrayRef<RuntimeValue> shape,
                                       ArrayRef<int64_t> ranges,
                                       size_t &operand, size_t &integer,
                                       Location loc);
  std::optional<RuntimeValue> lookahead(Path &p, Value v, Value forbidden,
                                        unsigned depth);
  Type cutResultType(Path &p, Value result, Type type, Location loc);
  Type unionType(ArrayRef<PValue> vals, Type type);
};

} // namespace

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
  exits.push_back(Exit{p, std::move(outcome), {}, std::nullopt});
}

Block *Specializer::postDominator(func::FuncOp func, Block *block) {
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
      if (c.fixed) {
        fail(op.getLoc(), "branch on an ARBITRARY integer without a range");
        return {};
      }
      if (c.isStatic()) {
        if (c.value.isUnspecified()) {
          fail(op.getLoc(), "branch on an unspecified value");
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
      if (llvm::count(activeBranches, key) > 300) {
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
      if (!postDom && p.frames.size() == depth)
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
      activeBranches.pop_back();
      if (failed)
        return {};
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

void Specializer::refine(Path &p, Value condition, bool taken) {
  Operation *def = condition.getDefiningOp();
  if (!def)
    return;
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
  if (auto a = dyn_cast<arith::AndIOp>(def)) {
    if (taken) {
      refine(p, a.getLhs(), true);
      refine(p, a.getRhs(), true);
    }
    return;
  }
  if (auto o = dyn_cast<arith::OrIOp>(def)) {
    if (!taken) {
      refine(p, o.getLhs(), false);
      refine(p, o.getRhs(), false);
    }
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
    set(p, lhs, intValue(a.dyn->residual, r));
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
    if (taken && b.isStatic() && !a.isStatic())
      set(p, lhs,
          PValue::of(b.value).from(
              a.kind == PValue::Kind::Dynamic ? a.dyn->residual : Value()));
  }
}

Step Specializer::unwind(Path &p, PValue exception, Location loc) {
  while (true) {
    p.frames.pop_back();
    if (p.frames.empty()) {
      Exit exit{p, "", {}, std::nullopt};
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
      Value v = materialize(p, a, type, {}, op.getLoc());
      if (!v)
        return Step::Failed;
      operands.push_back(v);
    }
    SmallVector<Type> resultTypes;
    for (Value r : op.getResults()) {
      Type t = cutResultType(p, r, r.getType(), op.getLoc());
      if (!t)
        return Step::Failed;
      resultTypes.push_back(t);
    }
    OpBuilder b = at(p);
    auto cut = ISA::CutOp::create(
        b, op.getLoc(), resultTypes, baseName(calleeName), operands,
        callee->hasAttr("isa.setter"),
        parameters.empty() ? DenseI64ArrayAttr()
                           : b.getDenseI64ArrayAttr(parameters));
    if (callee->hasAttr("isa.qualifier") &&
        callee->getAttrOfType<StringAttr>("isa.qualifier").getValue() ==
            "noreturn") {
      exitWith(p, "Cut_" + baseName(calleeName).str());
      return Step::Terminated;
    }
    std::function<PValue(Value, Type)> lift = [&](Value r,
                                                  Type type) -> PValue {
      if (llvm::isa<ap::BitsType>(type))
        return bitsOf(p, r);
      if (llvm::isa<ap::IntType>(type)) {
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
    return Step::Continue;
  }
  return splitRequest && !failed ? Step::Split : Step::Failed;
}

/// Requests a split on every value in the range of an integer, so that each
/// copy runs the operation with its value, including values the operation
/// rejects.
bool Specializer::needStatic(Path &p, Operation &op, unsigned operand,
                             const PValue &v, StringRef what) {
  std::optional<Interval> r = rangeOf(v);
  if (!r || v.kind != PValue::Kind::Dynamic)
    return fail(op.getLoc(), what + " without a bounded range");
  APInt count = num::sub(r->hi, r->lo);
  if (num::compare(count, num::integer(128)) >= 0)
    return fail(op.getLoc(), what + " with too many possible values to split");
  splitRequest = {op.getOperand(operand), *r};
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
    return r;
  };
  replaceOne = [&](const PValue &v, Type type) -> PValue {
    if (v.kind == PValue::Kind::Aggregate) {
      std::vector<PValue> elements;
      bool changed = false;
      for (auto [i, e] : llvm::enumerate(*v.elements)) {
        Type element;
        if (auto structType = llvm::dyn_cast<hw::StructType>(type))
          element = structType.getElements()[i].type;
        else if (auto array = llvm::dyn_cast<ISA::ArrayType>(type))
          element = array.getElementType();
        elements.push_back(replace(e, element));
        changed |= elements.back().kind != e.kind;
      }
      return changed ? PValue::aggregate(std::move(elements)) : v;
    }
    if (v.kind == PValue::Kind::Exception) {
      auto decl = module.lookupSymbol<ISA::ExceptionTypeOp>(v.name);
      PValue payload = replace(*v.payload, decl.getPayload());
      return payload.kind != v.payload->kind
                 ? PValue::exception(v.name, payload)
                 : v;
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
          replace(v, key.getType()).kind != v.kind) {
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

/// Splits a path on every value of the integer a width needs, with a
/// dispatch in the residual code, and merges the copies where they leave the
/// frame or reach the point this path stops at.
SmallVector<Path> Specializer::split(Path p, Operation &op, Operation *stop,
                                     size_t depth) {
  auto [value, range] = *splitRequest;
  splitRequest.reset();
  Location loc = op.getLoc();
  PValue current = get(p, value);
  if (current.kind != PValue::Kind::Dynamic || !current.dyn->residual) {
    fail(loc, "split on a value without a residual form");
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
  // A split on the source bits is taken only when the integer has at least
  // half as many values as there are assignments of the bits, since every
  // assignment of the bits is a copy.
  bool fromSources = closed && sourceBits <= 7;
  if (fromSources) {
    APInt count = num::add(num::sub(range.hi, range.lo), num::integer(1));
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
    for (uint64_t a = 0; a < (uint64_t(1) << sourceBits); ++a) {
      DenseMap<Value, RuntimeValue> assignment;
      unsigned shift = 0;
      for (auto [v, width] : keys) {
        APInt bits(width, (a >> shift) & ((uint64_t(1) << width) - 1));
        assignment[v] = width == 1 ? RuntimeValue::boolean(bits[0])
                                   : RuntimeValue::bits(bits);
        shift += width;
      }
      assignments.push_back(std::move(assignment));
    }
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
    for (APInt k = range.lo; num::compare(k, range.hi) <= 0;
         k = num::add(k, num::integer(1))) {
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
    if (!get(q, value).isStatic()) {
      fail(loc, "a split did not determine the width");
      return {};
    }
    for (Path &r : runPath(std::move(q), armStop, armDepth))
      arrived.push_back(std::move(r));
  }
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
    if (!next || at->hasTrait<OpTrait::IsTerminator>()) {
      if (d == depth && stop)
        break;
      next = nullptr;
    }
    SmallVector<Path> moved;
    for (Path &q : pending)
      for (Path &r : runPath(std::move(q), next, d))
        moved.push_back(std::move(r));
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

SmallVector<Path> Specializer::mergePaths(SmallVector<Path> paths) {
  using Key = std::pair<size_t, Operation *>;
  llvm::MapVector<Key, SmallVector<size_t>> groups;
  for (size_t i = 0; i < paths.size(); ++i)
    groups[{paths[i].frames.size(), &*paths[i].frames.back()->ip}].push_back(i);
  SmallVector<Path> result;
  for (auto &[key, members] : groups) {
    SmallVector<SmallVector<Path *>> clusters;
    for (size_t i : members) {
      Path &q = paths[i];
      bool placed = false;
      for (SmallVector<Path *> &cluster : clusters) {
        Path &rep = *cluster.front();
        bool ok = true;
        for (size_t level = 0; ok && level < rep.frames.size(); ++level) {
          Frame &a = *rep.frames[level], &b = *q.frames[level];
          if (&a == &b)
            continue;
          Operation *position = positionOf(a);
          for (auto &[v, pv] : a.values) {
            auto it = b.values.find(v);
            if (it != b.values.end() &&
                !compatible(pv, it->second, v.getType()) &&
                isLive(v, position)) {
              ok = false;
              break;
            }
          }
        }
        if (ok) {
          for (auto &[name, value] : q.globals) {
            auto global = module.lookupSymbol<var::GlobalOp>(name);
            PValue other = readGlobal(rep, name);
            if (!compatible(value, other, global.getType())) {
              ok = false;
              break;
            }
          }
        }
        if (ok) {
          cluster.push_back(&q);
          placed = true;
          break;
        }
      }
      if (!placed)
        clusters.push_back({&q});
    }
    if (clusters.size() > 128) {
      fail(key.second->getLoc(),
           "too many copies of a continuation with different widths");
      return {};
    }
    for (SmallVector<Path *> &cluster : clusters) {
      if (cluster.size() == 1) {
        result.push_back(*cluster.front());
        continue;
      }
      std::optional<Path> merged = mergeCluster(cluster, key.second->getLoc());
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
  if (llvm::all_of(known, [&](const PValue &v) { return same(v, known[0]); })) {
    PValue result = known[0];
    if (llvm::any_of(
            vals, [&](const PValue &v) { return v.origin != result.origin; }))
      result.origin = nullptr;
    return result;
  }
  SmallVector<SmallVector<PValue>> elements;
  bool structured = true;
  for (const PValue &v : vals) {
    std::optional<SmallVector<PValue>> e = elementsOf(v, type);
    if (!e) {
      structured = false;
      break;
    }
    elements.push_back(std::move(*e));
  }
  if (structured) {
    size_t count = elements.front().size();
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
    for (const PValue &v : vals) {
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
      return PValue::dynamic(Dyn{common, {}, {}});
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
    return bitsOf(*paths.front(), arg);
  return PValue::dynamic(Dyn{arg, {}, {}});
}

//===----------------------------------------------------------------------===//
// State
//===----------------------------------------------------------------------===//

unsigned Specializer::rootInput(StringAttr global) {
  auto it = rootInputs.find(global);
  if (it != rootInputs.end())
    return it->second;
  auto op = module.lookupSymbol<var::GlobalOp>(global);
  InputInfo info;
  info.global = global;
  info.type = op.getType();
  if (Cell *cell = machine.getGlobal(global))
    info.initial = cell->value;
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

PValue Specializer::initialGlobal(StringAttr name) {
  auto it = initialGlobals.find(name);
  if (it != initialGlobals.end())
    return it->second;
  auto op = module.lookupSymbol<var::GlobalOp>(name);
  PValue value;
  if (op.getKind() == var::GlobalKind::var) {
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
  return entry->addArgument(type, loc);
}

Value Specializer::argument(unsigned id, Location loc) {
  InputInfo &info = inputs[id];
  if (info.argument)
    return info.argument;
  Type target;
  std::optional<Interval> range;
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
      fail(loc, "the global " +
                    formatPath(module, {info.global, info.path, info.type}) +
                    " is an integer input without a bounded range");
      return nullptr;
    }
    range = info.range;
    target = builder.getIntegerType(widthOf(*info.range));
    break;
  default:
    fail(loc, "the global " +
                  formatPath(module, {info.global, info.path, info.type}) +
                  " is an input of an unsupported type");
    return nullptr;
  }
  info.argument = addArgument(
      target,
      "global:" + formatPath(module, {info.global, info.path, info.type}),
      range, loc);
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
  if (v.kind == PValue::Kind::Unread)
    return inputs[v.input].range;
  return std::nullopt;
}

Type Specializer::typeOf(const PValue &v, Type type) {
  switch (v.kind) {
  case PValue::Kind::Static:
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

/// Turns an input leaf into a dynamic value.
PValue Specializer::scalar(Path &p, const PValue &v, Type type, Location loc) {
  if (v.kind != PValue::Kind::Unread)
    return v;
  const RuntimeValue &initial = inputs[v.input].initial;
  if (initial.getKind() == RuntimeValue::Kind::Aggregate)
    return v;
  if (initial.getKind() == RuntimeValue::Kind::Int && !inputs[v.input].range)
    return v;
  if (initial.getKind() == RuntimeValue::Kind::Bits &&
      initial.getBits().getBitWidth() == 0)
    return PValue::of(initial);
  Value arg = argument(v.input, loc);
  if (!arg)
    return PValue::of(RuntimeValue());
  switch (initial.getKind()) {
  case RuntimeValue::Kind::Bits:
    return bitsOf(p, arg);
  case RuntimeValue::Kind::Int:
    return intValue(arg, *inputs[v.input].range);
  default:
    return PValue::dynamic(Dyn{arg, {}, {}});
  }
}

Value Specializer::materialize(Path &p, const PValue &input, Type type,
                               Type target, Location loc) {
  PValue v = scalar(p, input, type, loc);
  if (failed)
    return nullptr;
  fixedUsed |= v.fixed;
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

/// Evaluates a value that a later operation computes from static values,
/// without running the operations between.
std::optional<RuntimeValue>
Specializer::lookahead(Path &p, Value v, Value forbidden, unsigned depth) {
  if (v == forbidden || depth > 32)
    return std::nullopt;
  auto &values = p.frames.back()->values;
  auto it = values.find(v);
  if (it != values.end())
    return it->second.isStatic() ? std::optional(it->second.value)
                                 : std::nullopt;
  Operation *def = v.getDefiningOp();
  if (!def || !isMemoryEffectFree(def) || def->getNumResults() != 1)
    return std::nullopt;
  SmallVector<RuntimeValue> operands, results;
  for (Value operand : def->getOperands()) {
    std::optional<RuntimeValue> r = lookahead(p, operand, forbidden, depth + 1);
    if (!r)
      return std::nullopt;
    operands.push_back(*r);
  }
  if (!machine.evaluate(*def, operands, results))
    return std::nullopt;
  return results.front();
}

/// Returns the residual type of a result of a cut, which the facts the
/// importer attaches to the result determine.
Type Specializer::cutResultType(Path &p, Value result, Type type,
                                Location loc) {
  if (type.isInteger(1))
    return type;
  if (auto structType = llvm::dyn_cast<hw::StructType>(type)) {
    SmallVector<hw::StructType::FieldInfo> fields;
    for (auto [i, field] : llvm::enumerate(structType.getElements())) {
      Type t;
      for (Operation *user : result.getUsers())
        if (auto extract = dyn_cast<hw::StructExtractOp>(user))
          if (extract.getFieldIndex() == i) {
            t = cutResultType(p, extract.getResult(), field.type, loc);
            break;
          }
      if (!t) {
        if (!failed)
          fail(loc, "a field of the result of a cut has no static type");
        return {};
      }
      fields.push_back({field.name, t});
    }
    return hw::StructType::get(builder.getContext(), fields);
  }
  if (llvm::isa<ISA::EnumType>(type))
    return type;
  for (Operation *user : result.getUsers()) {
    if (auto assume = dyn_cast<ap::BitsAssumeWidthOp>(user)) {
      std::optional<RuntimeValue> width =
          lookahead(p, assume.getWidth(), result, 0);
      if (width && width->getKind() == RuntimeValue::Kind::Int &&
          !width->getInt().isNegative() && !width->getInt().isZero())
        return builder.getIntegerType(width->getInt().getZExtValue());
    }
    if (auto assume = dyn_cast<ap::IntAssumeOp>(user)) {
      SmallVector<APInt> bounds;
      for (Value bound : assume.getBounds()) {
        std::optional<RuntimeValue> b = lookahead(p, bound, result, 0);
        if (!b || b->getKind() != RuntimeValue::Kind::Int)
          break;
        bounds.push_back(b->getInt());
      }
      if (bounds.size() == assume.getBounds().size() && !bounds.empty())
        return builder.getIntegerType(widthOf(span(bounds)));
    }
  }
  if (!failed)
    fail(loc, "the result of a cut has no static type");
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
  auto ring = [&](Interval r, auto build) {
    if (isPoint(r))
      return result(PValue::of(RuntimeValue::integer(r.lo)));
    unsigned width = widthOf(r);
    Value a = intAt(p, operands[0], width, loc);
    Value b = operands.size() > 1 ? intAt(p, operands[1], width, loc) : Value();
    if (!a || (operands.size() > 1 && !b))
      return false;
    OpBuilder bld = at(p);
    return result(intValue(build(bld, a, b), r));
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
    return ring(r, [&](OpBuilder &bld, Value x, Value y) -> Value {
      if (isa<ap::IntAddOp>(op))
        return comb::AddOp::create(bld, loc, x, y);
      if (isa<ap::IntSubOp>(op))
        return comb::SubOp::create(bld, loc, x, y);
      return comb::MulOp::create(bld, loc, x, y);
    });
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
    return ring(r, [&](OpBuilder &bld, Value x, Value) -> Value {
      Value zero = hw::ConstantOp::create(
          bld, loc, APInt(x.getType().getIntOrFloatBitWidth(), 0));
      return comb::SubOp::create(bld, loc, zero, x);
    });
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
      if (!info.argument)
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
    return result(intValue(residual, r));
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
    // The bits from the least significant, each static or an i1 of the
    // residual code. The bits of a run come from one slice of it, which other
    // uses of the run share, so that a split on the result is a split on
    // that slice.
    SmallVector<std::pair<std::optional<bool>, Value>> bits;
    for (const Segment &s : *segments) {
      Value run = s.constant ? Value()
                             : this->slice(p, s.residual, s.low, s.width, loc);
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
    if (isa<ap::BitsCountOnesOp>(op)) {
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
      return result(
          intValue(sum, {num::integer(ones), num::integer(ones + dynamic)}));
    }
    // The position is a chain of selections over the dynamic bits, starting
    // from the nearest static one, which decides every bit past it.
    bool highest = isa<ap::BitsHighestSetBitOp>(op);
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
    Interval range = highest
                         ? Interval{num::integer(start), num::integer(bound)}
                         : Interval{num::integer(bound), num::integer(start)};
    return result(intValue(acc, range));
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
  if (auto eq = dyn_cast<ISA::EnumEqOp>(op)) {
    Type type = eq.getLhs().getType();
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
  auto source = symbols.lookup<func::FuncOp>(root.function);
  if (!source || source.isExternal())
    return fail(module.getLoc(), "unknown root function " + root.function);
  Location loc = source.getLoc();
  unsigned expected = root.encoding.empty() ? 0 : 1;
  if (source.getNumArguments() != expected)
    return fail(loc, "root " + root.name + " takes " +
                         Twine(source.getNumArguments()) +
                         " arguments, expected " + Twine(expected));
  argNames.clear();
  argRanges.clear();
  inputs.clear();
  rootInputs.clear();
  choices.clear();
  initialGlobals.clear();
  exits.clear();
  argSlices.clear();
  encoding = root.encoding;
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
  if (!root.encoding.empty()) {
    auto splitOf = [&](unsigned bit) -> std::optional<size_t> {
      for (auto [i, s] : llvm::enumerate(root.splits))
        if (bit <= s.first && bit >= s.second)
          return i;
      return std::nullopt;
    };
    for (unsigned bit = 0; bit < 32; ++bit) {
      if (root.encoding[31 - bit] != 'x')
        continue;
      std::optional<size_t> split = splitOf(bit);
      if (!runs.empty() && runs.back().low + runs.back().width == bit &&
          runs.back().split == split)
        ++runs.back().width;
      else
        runs.push_back({bit, 1, {}, split});
    }
    for (Run &run : runs)
      run.argument =
          addArgument(b.getIntegerType(run.width),
                      "encoding[" + std::to_string(run.low + run.width - 1) +
                          ":" + std::to_string(run.low) + "]",
                      std::nullopt, loc);
  }

  // Each assignment of the split ranges is specialized separately, after a
  // dispatch on their values.
  uint64_t assignments = 1;
  for (auto [high, low] : root.splits)
    assignments <<= (high - low + 1);
  if (assignments > 256)
    return fail(loc, "too many assignments of split bits");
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
      for (unsigned bit = 0; bit < 32;) {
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
        s.constant = APInt(1, root.encoding[31 - bit] == '1');
        segments.push_back(s);
        ++bit;
      }
      args.push_back(bitsValue(std::move(segments)));
    }
    enter(p, &source.getBody().front(), args);
    runPath(std::move(p), nullptr, 1);
  }
  if (failed)
    return false;
  return finalize(loc);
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
  // A path that leaves a pinned value changed ends with the outcome Unpinned.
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
  }

  // Every leaf of a global that some path wrote is an output.
  SmallVector<StatePath> leaves;
  auto isPinned = [&](const StatePath &where) {
    return llvm::any_of(pinned, [&](const Pinned &pin) {
      return pin.where.global == where.global && pin.where.path == where.path;
    });
  };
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
  }
  for (unsigned i = 0; i < resultTypes.size(); ++i)
    function.setResultAttr(i, "isa.output",
                           builder.getStringAttr(resultNames[i]));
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
  if (fixedUsed)
    function->setAttr("isa.fixed", builder.getUnitAttr());
  return true;
}

OwningOpRef<ModuleOp> Specializer::run() {
  if (!machine.initialize()) {
    err << "specialization error: the global initializers failed\n";
    return nullptr;
  }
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
    std::optional<RuntimeValue> value = parseValue(text, where->type, &like);
    if (!value) {
      err << "specialization error: invalid value " << text << " for " << path
          << "\n";
      return nullptr;
    }
    pinned.push_back({*where, *value});
  }
  residual = ModuleOp::create(module.getLoc());
  ISA::setStage(residual, ISA::Stage::Static);
  OwningOpRef<ModuleOp> owned(residual);
  for (const Root &root : config.roots)
    if (!specializeRoot(root))
      return nullptr;
  return owned;
}

//===----------------------------------------------------------------------===//
// Entry points
//===----------------------------------------------------------------------===//

LogicalResult isakit::spec::prepareModule(ModuleOp module,
                                          const Config &config) {
  for (auto func : module.getOps<func::FuncOp>()) {
    StringRef name = func.getSymName();
    bool keep = llvm::any_of(
        config.roots, [&](const Root &root) { return root.function == name; });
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
