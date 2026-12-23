//===- Specializer.h - The partial evaluator --------------------*- C++ -*-===//
//
// The values, paths, and specializer class of the partial evaluator, which
// PartialEvaluator.cpp and Reals.cpp implement.
//
//===----------------------------------------------------------------------===//

#ifndef ISAKIT_LIB_SPECIALIZE_SPECIALIZER_H
#define ISAKIT_LIB_SPECIALIZE_SPECIALIZER_H

#include "Configured.h"
#include "isakit/Dialect/AP/AP.h"
#include "isakit/Dialect/AP/Arith.h"
#include "isakit/Dialect/ISA/ISA.h"
#include "isakit/Specialize/PartialEvaluator.h"

#include "circt/Dialect/Comb/CombOps.h"
#include "circt/Dialect/HW/HWOps.h"
#include "mlir/Analysis/CFGLoopInfo.h"
#include "mlir/Analysis/Liveness.h"
#include "mlir/Dialect/Arith/IR/Arith.h"
#include "mlir/Dialect/ControlFlow/IR/ControlFlowOps.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "mlir/IR/Dominance.h"
#include "mlir/IR/SymbolTable.h"
#include "llvm/ADT/MapVector.h"

namespace isakit::spec::detail {

using namespace mlir;
namespace ap = isakit::ap;
namespace num = isakit::ap::num;
namespace ISA = isakit::isa;
namespace comb = circt::comb;
namespace hw = circt::hw;
using llvm::APInt;
// The casts of LLVM, which the namespace isakit::isa would hide.
using llvm::cast;
using llvm::cast_or_null;
using llvm::dyn_cast;
using llvm::dyn_cast_or_null;
using llvm::isa;
using llvm::isa_and_nonnull;

//===----------------------------------------------------------------------===//
// Partially static values
//===----------------------------------------------------------------------===//

/// An inclusive range of integers.
struct Interval {
  APInt lo, hi;
};

inline Interval point(const APInt &v) { return {v, v}; }

inline APInt minOf(const APInt &a, const APInt &b) {
  return num::compare(a, b) <= 0 ? a : b;
}

inline APInt maxOf(const APInt &a, const APInt &b) {
  return num::compare(a, b) >= 0 ? a : b;
}

inline Interval hull(const Interval &a, const Interval &b) {
  return {minOf(a.lo, b.lo), maxOf(a.hi, b.hi)};
}

/// Returns the interval spanning a set of values.
inline Interval span(ArrayRef<APInt> values) {
  Interval r = point(values.front());
  for (const APInt &v : values.drop_front())
    r = hull(r, point(v));
  return r;
}

/// Returns the width of the smallest signed integer type covering a range,
/// with at least two bits so that integers stay apart from booleans.
inline unsigned widthOf(const Interval &r) {
  return std::max({2u, r.lo.getSignificantBits(), r.hi.getSignificantBits()});
}

inline bool isPoint(const Interval &r) { return num::compare(r.lo, r.hi) == 0; }

/// A run of bits of a partially static bitvector.
struct Segment {
  unsigned width = 0;
  std::optional<APInt> constant;
  Value residual;
  unsigned low = 0;
};

struct RealParts;

/// What the residual code knows about a dynamic scalar.
struct Dyn {
  /// The residual value of an integer, boolean, or enumeration label.
  Value residual;
  /// The range of an integer.
  std::optional<Interval> range;
  /// The bits of a bitvector, least significant first.
  SmallVector<Segment> segments;
  /// The labels an enumeration may hold, by index, when they are known.
  std::optional<SmallVector<unsigned>> labels = std::nullopt;
  /// A residual value that holds every bit of a bitvector, including the bits
  /// that its segments know as constants.
  Value whole = nullptr;
};

struct Linear;
struct Offset;

class PValue {
public:
  enum class Kind {
    Static,
    Dynamic,
    Aggregate,
    Exception,
    Unread,
    Global,
    Real
  };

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
  /// The parts of a dynamic real.
  std::shared_ptr<const RealParts> real;
  /// The linear form of a dynamic integer, when it has terms other than its
  /// own residual value.
  std::shared_ptr<const Linear> linear;
  /// A dynamic bitvector as another plus a constant, when it was computed
  /// so.
  std::shared_ptr<const Offset> offset;
  StringAttr name;
  unsigned input = 0;
};

inline bool sameSegments(const Dyn &a, const Dyn &b) {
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

/// A bitvector as the sum, modulo its width, of the bitvector of a base and a
/// constant. A null base stands for zero. Subtracting two bitvectors with the
/// same base leaves the difference of their constants, as subtracting an
/// address from another computed from it by an addition does.
struct Offset {
  std::shared_ptr<const Dyn> base;
  APInt constant;
};

/// A real `(-1)^sign * magnitude * 2^exponent` with an unsigned magnitude.
/// A precision of zero means the value is exact. Otherwise the value is the
/// exact value rounded to odd at the last bit of the magnitude, and a
/// normalized magnitude has `precision` bits.
struct RealParts {
  PValue sign;
  Value magnitude;
  PValue exponent;
  unsigned precision = 0;
  /// Whether the magnitude is zero or has its highest bit set.
  bool normalized = false;
};

/// A dynamic integer as a sum of multiples of the residual values of other
/// integers and a constant. Additions, subtractions, and multiplications by
/// constants combine linear forms, so terms that cancel leave a constant or a
/// narrower interval than the operations would.
struct Linear {
  struct Term {
    PValue atom;
    APInt coefficient;
  };
  SmallVector<Term, 2> terms;
  APInt constant;
};

/// The most terms a linear form keeps.
inline constexpr unsigned kMaxLinearTerms = 4;

/// Returns the linear form of an integer, or nullopt when it is not static
/// and has no residual value with a range.
inline std::optional<Linear> linearOf(const PValue &v) {
  if (v.isStatic()) {
    if (v.value.getKind() != RuntimeValue::Kind::Int)
      return std::nullopt;
    return Linear{{}, v.value.getInt()};
  }
  if (v.kind != PValue::Kind::Dynamic || !v.dyn->residual || !v.dyn->range)
    return std::nullopt;
  if (v.linear)
    return *v.linear;
  PValue atom = v;
  atom.linear.reset();
  return Linear{{{atom, num::integer(1)}}, num::integer(0)};
}

/// Returns `a + scale * b`.
inline Linear combine(const Linear &a, const Linear &b, const APInt &scale) {
  Linear r = a;
  r.constant = num::add(a.constant, num::mul(b.constant, scale));
  for (const Linear::Term &t : b.terms) {
    APInt c = num::mul(t.coefficient, scale);
    auto it = llvm::find_if(r.terms, [&](const Linear::Term &u) {
      return u.atom.dyn->residual == t.atom.dyn->residual;
    });
    if (it == r.terms.end()) {
      r.terms.push_back({t.atom, c});
      continue;
    }
    it->coefficient = num::add(it->coefficient, c);
    // Two values with one residual value hold both of their ranges.
    const Interval &x = *it->atom.dyn->range, &y = *t.atom.dyn->range;
    if (num::compare(y.lo, x.lo) > 0 || num::compare(y.hi, x.hi) < 0) {
      Dyn d = *it->atom.dyn;
      d.range = Interval{maxOf(x.lo, y.lo), minOf(x.hi, y.hi)};
      it->atom.dyn = std::make_shared<const Dyn>(std::move(d));
    }
  }
  llvm::erase_if(r.terms,
                 [](const Linear::Term &t) { return t.coefficient.isZero(); });
  return r;
}

/// Returns the interval of the values of a linear form.
inline Interval linearRange(const Linear &l) {
  Interval r{l.constant, l.constant};
  for (const Linear::Term &t : l.terms) {
    const Interval &a = *t.atom.dyn->range;
    APInt x = num::mul(a.lo, t.coefficient), y = num::mul(a.hi, t.coefficient);
    r.lo = num::add(r.lo, num::min(x, y));
    r.hi = num::add(r.hi, num::max(x, y));
  }
  return r;
}

/// The layout of the residual values that hold a set of reals: a magnitude
/// width, either a static exponent the magnitudes are aligned to or the range
/// of a dynamic exponent, whether any of them is rounded to odd, and whether
/// every magnitude is normalized.
struct RealLayout {
  unsigned width = 1;
  std::optional<APInt> exponent;
  Interval range;
  unsigned precision = 0;
  bool normalized = false;
};

enum class BitScan { Highest, Lowest, Count };

inline num::Rational dyadic(bool negative, const APInt &magnitude,
                            const APInt &exponent) {
  APInt n = magnitude.zext(magnitude.getBitWidth() + 1);
  APInt d(2, 1);
  if (exponent.isNegative()) {
    uint64_t k = num::absolute(exponent).getZExtValue();
    d = APInt::getOneBitSet(k + 2, k);
  } else {
    uint64_t k = exponent.getZExtValue();
    n = n.zext(n.getBitWidth() + k);
    n <<= k;
  }
  if (negative)
    n = num::neg(n);
  return num::rational(n, d);
}

inline bool same(const PValue &a, const PValue &b);

inline bool sameReal(const RealParts &a, const RealParts &b) {
  return a.magnitude == b.magnitude && a.precision == b.precision &&
         a.normalized == b.normalized && same(a.sign, b.sign) &&
         same(a.exponent, b.exponent);
}

/// Returns whether two values are the same value.
inline bool same(const PValue &a, const PValue &b) {
  if (a.kind != b.kind)
    return false;
  switch (a.kind) {
  case PValue::Kind::Static:
    return equal(a.value, b.value);
  case PValue::Kind::Dynamic:
    if (a.dyn == b.dyn)
      return true;
    if (a.dyn->labels != b.dyn->labels)
      return false;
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
  case PValue::Kind::Real:
    return a.real == b.real || sameReal(*a.real, *b.real);
  }
  return false;
}

/// Returns whether a value is a whole array in the residual code.
inline bool isWhole(const PValue &v) {
  return v.kind == PValue::Kind::Dynamic && v.dyn->residual &&
         llvm::isa<hw::ArrayType>(v.dyn->residual.getType());
}

/// Returns whether an operand of an operation selects a value or decides a
/// shape, which a fixed choice may not.
inline bool decidesShape(Operation &op, unsigned operand) {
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
inline unsigned indexWidth(uint64_t length) {
  return llvm::Log2_64_Ceil(length);
}

inline unsigned bitsWidth(const Dyn &d) {
  unsigned width = 0;
  for (const Segment &s : d.segments)
    width += s.width;
  return width;
}

//===----------------------------------------------------------------------===//
// Paths
//===----------------------------------------------------------------------===//

/// The most times a dynamic branch of a loop nests within itself.
inline constexpr unsigned kMaxLoopNesting = 300;

struct Frame {
  func::FuncOp func;
  DenseMap<Value, PValue> values;
  Block::iterator ip;
  /// The call or invoke waiting for the frame above.
  Operation *pending = nullptr;
  /// The headers of the loops whose last test was static.
  DenseSet<Block *> countedLoops;
};

struct Path {
  SmallVector<std::shared_ptr<Frame>> frames;
  /// The values of the globals the path touched.
  llvm::MapVector<StringAttr, PValue> globals;
  Block *insert = nullptr;
  /// The residual conditions the path assumes, with their values.
  std::vector<std::pair<Value, bool>> facts;
  /// The branches of loops the path split on, by frame depth.
  SmallVector<std::pair<size_t, Operation *>> loopSplits;
  /// The values that branches narrowed enumeration inputs to, by input, which
  /// later reads of the inputs see.
  DenseMap<unsigned, PValue> narrowed;
};

/// A path that ended the root.
struct Exit {
  Path path;
  std::string outcome;
  StringAttr exceptionType;
  std::optional<PValue> payload;
  /// The values a root that takes arguments returns, on a path that retires.
  SmallVector<PValue> results;
};

/// A global or an argument of the root, or an element of one, whose value
/// the root reads.
struct InputInfo {
  StringAttr global;
  SmallVector<unsigned> path;
  Type type;
  RuntimeValue initial;
  std::optional<Interval> range;
  /// The bits of a bitvector that the configuration pins, which reads of the
  /// input see as constants.
  std::optional<BitPattern> pattern;
  /// The labels of an enumeration that the configuration allows, which reads
  /// of the input may hold.
  std::optional<SmallVector<unsigned>> labels;
  Value argument;
  DenseMap<unsigned, unsigned> children;
  /// The input this input is an element of.
  std::optional<unsigned> parent;
  /// The argument of the root that this input is a leaf of, at `path`, when
  /// it is not a global.
  std::optional<unsigned> parameter;
  /// Whether something needed the range of this integer argument, which has
  /// none.
  bool rangeNeeded = false;
};

struct Pinned {
  StatePath where;
  RuntimeValue value;
};

/// A bitvector leaf that the configuration pins in some of its bits.
struct PartialPin {
  StatePath where;
  BitPattern pattern;
};

/// An enumeration leaf that the configuration pins to one of several labels.
struct LabelPin {
  StatePath where;
  SmallVector<unsigned> labels;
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
  std::vector<PartialPin> partialPins;
  std::vector<LabelPin> labelPins;
  std::optional<BitPattern> patternOf(const InputInfo &info);
  std::optional<SmallVector<unsigned>> pinnedLabels(const InputInfo &info);
  std::optional<SmallVector<unsigned>> labelsOf(ArrayRef<PValue> vals,
                                                Type type);
  PValue mergedBits(ArrayRef<Path *> paths, ArrayRef<PValue> vals, Value arg,
                    Location loc);
  DenseMap<Operation *, std::unique_ptr<PostDominanceInfo>> postDominance;
  DenseMap<Operation *, std::unique_ptr<Liveness>> liveness;

  // The state of the root being specialized.
  func::FuncOp function;
  /// The function of the dynamic IR that the root specializes.
  func::FuncOp source;
  /// Whether the root takes arguments other than an instruction, whose
  /// leaves are inputs and whose result is an output.
  bool typedRoot = false;
  Block *entry = nullptr;
  SmallVector<std::string> argNames;
  SmallVector<std::optional<Interval>> argRanges;
  SmallVector<std::optional<SmallVector<unsigned>>> argLabels;
  std::vector<InputInfo> inputs;
  DenseMap<StringAttr, unsigned> rootInputs;
  llvm::StringMap<Value> choices;
  DenseMap<StringAttr, PValue> initialGlobals;
  /// The reasons why the configuration does not decide the values of some
  /// immutable globals.
  DenseMap<StringAttr, std::string> undecidedGlobals;
  std::vector<Exit> exits;
  /// The encoding pattern of the root, with x for free bits.
  std::string encoding;
  /// The patterns, with x for free bits, that the instruction of the root
  /// does not match.
  SmallVector<StringRef> exclude;
  /// The lowest bit of the encoding that each argument of a run of free bits
  /// of the encoding holds.
  DenseMap<Value, unsigned> encodingRuns;
  /// Whether the residual code holds a value of a fixed choice.
  bool fixedUsed = false;
  /// The slices of function arguments, created once at the start of the
  /// function so that values depending on the same bits share them.
  DenseMap<std::tuple<Value, unsigned, unsigned>, Value> argSlices;
  SmallVector<std::pair<size_t, Operation *>> activeBranches;
  /// A dynamic integer, with its range, that the path is split on.
  std::optional<std::pair<PValue, Interval>> splitRequest;
  /// The residual values of the splits whose copies are running.
  DenseSet<Value> splitting;
  /// The positions of the values of the module in a walk of it, which give
  /// the values a deterministic order.
  DenseMap<Value, unsigned> positions;

  unsigned orderOf(Value v);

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
  void setRefined(Path &p, Value v, PValue nv);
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
  std::string inputName(const InputInfo &info);
  std::string describeInput(const InputInfo &info);
  std::optional<PValue> rootArgument(const Root &root,
                                     const ArgumentShape &argument,
                                     const RuntimeValue &shape,
                                     ArgumentPath where, Location loc);
  std::optional<PValue> integerArgument(const ArgumentShape &argument,
                                        InputInfo info,
                                        const std::string *text, Location loc);
  Value wholeArgument(unsigned input, Location loc);
  Type declaredType(unsigned id);
  bool declareInput(unsigned id, SmallVectorImpl<Attribute> &state);
  bool declareState();
  std::optional<unsigned> arrayInput(ArrayRef<PValue> elements);
  Value arrayIndex(Path &p, const PValue &index, Interval range,
                   uint64_t length, Location loc);
  PValue elementValue(Path &p, Value residual, Type type);
  Value addArgument(Type type, std::string name, std::optional<Interval> range,
                    Location loc);

  /// The operations of the dynamic IR that computed residual conditions.
  DenseMap<Value, Value> conditions;
  /// Whether each block of the dynamic IR that was asked about can reach
  /// itself.
  DenseMap<Block *, bool> cycles;
  bool onCycle(Block *block);
  /// The natural loops of each region of the dynamic IR that was asked
  /// about.
  struct Loops {
    std::unique_ptr<DominanceInfo> dominance;
    std::unique_ptr<CFGLoopInfo> info;
  };
  DenseMap<Region *, Loops> loops;
  CFGLoop *loopOf(Block *block);
  bool inLoopOf(Block *block, Block *of);
  bool definedBefore(Value v, Operation *op);
  void recordLoopTest(Path &p, cf::CondBranchOp branch, bool isStatic);
  /// The results of iterationJoin.
  DenseMap<Block *, Block *> iterationJoins;
  Block *iterationJoin(Block *block);

  // Reals.
  std::optional<RealParts> realParts(Path &p, const PValue &v, Location loc);
  PValue realValue(RealParts parts);
  PValue addInts(Path &p, const PValue &a, const PValue &b, bool subtract,
                 Location loc);
  Value boolAt(Path &p, const PValue &v, Location loc);
  PValue notBool(Path &p, const PValue &v, Location loc);
  Value zextTo(Path &p, Value v, unsigned width, Location loc);
  Value shiftAmount(Path &p, const PValue &amount, unsigned width,
                    Location loc);
  std::optional<RealParts> realFromInt(Path &p, const PValue &x, Location loc);
  std::optional<RealParts> realAdd(Path &p, const RealParts &a,
                                   const RealParts &b, Location loc);
  std::optional<RealParts> realAddExact(Path &p, const RealParts &a,
                                        const RealParts &b, Location loc);
  std::optional<RealParts> realAddOdd(Path &p, const RealParts &a,
                                      const RealParts &b, Location loc);
  std::optional<RealParts> realDivOdd(Path &p, const RealParts &a,
                                      const RealParts &b, Location loc);
  RealParts roundToOdd(Path &p, PValue sign, Value magnitude, Value sticky,
                       PValue lsb, unsigned precision, Location loc);
  PValue maxInts(Path &p, const PValue &a, const PValue &b, bool maximum,
                 Location loc);
  void refineInt(Path &p, Value v, Interval r);
  std::optional<RealParts> realMul(Path &p, const RealParts &a,
                                   const RealParts &b, Location loc);
  PValue bitScan(Path &p, ArrayRef<Segment> segments, BitScan kind,
                 Location loc);
  PValue highestBit(Path &p, Value magnitude, Location loc);
  PValue highestBit(Path &p, const RealParts &r, Location loc);
  PValue realRound(Path &p, const RealParts &x, APInt::Rounding rounding,
                   Location loc);
  PValue realCompare(Path &p, ap::Predicate predicate, const RealParts &a,
                     const RealParts &b, Location loc);
  bool realOp(Path &p, Operation &op, ArrayRef<PValue> operands);
  RealLayout realLayout(ArrayRef<std::optional<RealParts>> parts);
  std::tuple<Value, Value, Value> realAt(Path &p,
                                         const std::optional<RealParts> &r,
                                         const RealLayout &layout,
                                         Location loc);
  RealParts realOfLayout(Value sign, Value magnitude, Value exponent,
                         const RealLayout &layout);
  std::optional<bool> commonSign(ArrayRef<std::optional<RealParts>> parts);
  std::optional<PValue> mergeReals(ArrayRef<Path *> paths,
                                   ArrayRef<PValue> vals, Block *join,
                                   std::vector<SmallVector<Value>> &incoming,
                                   Location loc);
  PValue selectReal(Path &p, Value condition, const PValue &t, const PValue &f,
                    Location loc);
  bool realsCompatible(const PValue &a, const PValue &b);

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
  std::optional<PValue> collapse(const std::optional<Linear> &l,
                                 Interval &range);
  void attach(PValue &v, const std::optional<Linear> &l);
  Value intAt(Path &p, const PValue &v, unsigned width, Location loc);
  PValue intValue(Value residual, Interval range);
  PValue bitsValue(SmallVector<Segment> segments);
  PValue bitsOf(Path &p, Value residual);
  /// Returns whether only the instructions that the exclusions of the root
  /// leave out make bits of the encoding equal to static bits, so that an
  /// instruction of the root makes them differ.
  bool excludedEquality(ArrayRef<Segment> segments,
                        ArrayRef<std::optional<bool>> bits);
  std::optional<SmallVector<Segment>> segmentsOf(Path &p, const PValue &v,
                                                 Location loc);
  PValue select(Path &p, Value condition, const PValue &t, const PValue &f,
                Type type, Location loc);
  bool dynamicOp(Path &p, Operation &op, SmallVector<PValue> &operands);
  bool needStatic(Path &p, Operation &op, unsigned operand, const PValue &v,
                  StringRef what = "width");
  SmallVector<Path> split(Path p, Operation &op, Operation *stop, size_t depth);
  std::optional<PValue> loopKey(Path &p, Value condition, Block *branch);
  void substitute(Path &p, const DenseMap<Value, RuntimeValue> &assignment);
  std::optional<RuntimeValue>
  evaluateResidual(Value v, const DenseMap<Value, RuntimeValue> &assignment,
                   DenseMap<Value, std::optional<RuntimeValue>> &memo);
  void collectSources(Value v, llvm::SetVector<Value> &sources, bool &closed,
                      DenseSet<Value> &seen);
  std::optional<SmallVector<APInt>>
  possibleValues(Value v, DenseSet<Value> &visiting,
                 DenseMap<Value, std::optional<SmallVector<APInt>>> &memo);
  std::optional<SmallVector<APInt>>
  possibleValuesOf(Value v, DenseSet<Value> &visiting,
                   DenseMap<Value, std::optional<SmallVector<APInt>>> &memo);
  std::optional<SmallVector<APInt>> imageOf(Value residual,
                                            const Interval &range);
  bool fewValues(const PValue &v, const Interval &range);
  bool infeasible(Path &p, Operation &op, ArrayRef<PValue> operands);
  bool contradictsFacts(Path &p);
  bool arbitrary(Path &p, ISA::ArbitraryOp op);
  std::optional<PValue> arbitraryValue(Path &p, Type type,
                                       ArrayRef<RuntimeValue> shape,
                                       ArrayRef<int64_t> ranges,
                                       size_t &operand, size_t &integer,
                                       Location loc);
  std::optional<RuntimeValue> lookahead(Path &p, Value v, Operation *call,
                                        unsigned depth);
  bool fitsFacts(Path &p, const RuntimeValue &value, Value result,
                 Operation *call);
  Type cutResultType(Path &p, Value result, Type type, Operation *call,
                     SmallVectorImpl<std::optional<Interval>> &ranges);
  Type unionType(ArrayRef<PValue> vals, Type type);
};

} // namespace isakit::spec::detail

#endif // ISAKIT_LIB_SPECIALIZE_SPECIALIZER_H
