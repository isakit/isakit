//===- TypeInfo.h - Resolved type representation ----------------*- C++ -*-===//

#ifndef ASLKIT_SEMA_TYPEINFO_H
#define ASLKIT_SEMA_TYPEINFO_H

#include <cstdint>
#include <string>
#include <vector>

namespace aslkit {

enum class TyKind {
  Integer,
  Bits,
  Boolean,
  Bit,
  Real,
  String,
  Named,
  Tuple,
  Enum,
  Record,
  Exception,
  Array,
};

enum class ConstraintKind {
  Unconstrained,      // plain integer
  WellConstrained,    // integer{2,4} or integer{0..255}
  PendingConstrained, // integer{} (inferred from initializer)
  Parameterized,      // integer{N} (function type parameter)
};

struct IntConstraint {
  int64_t lo;
  int64_t hi; // lo == hi for exact constraint

  bool isExact() const { return lo == hi; }
  bool isEmpty() const { return lo > hi; }
  bool contains(int64_t v) const { return v >= lo && v <= hi; }

  static IntConstraint exact(int64_t v) { return {v, v}; }
  static IntConstraint range(int64_t lo, int64_t hi) { return {lo, hi}; }
};

struct Expr; // forward declaration
struct Type; // forward declaration

struct TyInfo {
  TyKind kind;
  int64_t width = -1;            // Bits: known width, -1 if dynamic
  const Expr *widthExpr = nullptr; // Original width expression (non-owning)
  std::string name;
  std::vector<TyInfo> elements;
  std::vector<std::string> fieldNames;

  // Integer constraints
  ConstraintKind constraintKind = ConstraintKind::Unconstrained;
  std::vector<IntConstraint> constraints; // for WellConstrained
  std::string paramName;                  // for Parameterized

  static TyInfo makeInteger() { return {TyKind::Integer}; }
  static TyInfo makeConstrainedInteger(std::vector<IntConstraint> cs) {
    TyInfo t{TyKind::Integer};
    if (!cs.empty()) {
      t.constraintKind = ConstraintKind::WellConstrained;
      t.constraints = std::move(cs);
    }
    return t;
  }
  static TyInfo makeParamInteger(const std::string &param) {
    TyInfo t{TyKind::Integer};
    t.constraintKind = ConstraintKind::Parameterized;
    t.paramName = param;
    return t;
  }
  static TyInfo makeBits(int64_t w) { return {TyKind::Bits, w}; }
  static TyInfo makeBit() { return {TyKind::Bit, 1}; }
  static TyInfo makeBoolean() { return {TyKind::Boolean}; }
  static TyInfo makeReal() { return {TyKind::Real}; }
  static TyInfo makeString() { return {TyKind::String}; }
  static TyInfo makeNamed(const std::string &n) {
    TyInfo t;
    t.kind = TyKind::Named;
    t.name = n;
    return t;
  }
  static TyInfo makeTuple(std::vector<TyInfo> elems) {
    TyInfo t;
    t.kind = TyKind::Tuple;
    t.elements = std::move(elems);
    return t;
  }
  static TyInfo makeEnum(const std::string &n,
                          std::vector<std::string> values) {
    TyInfo t;
    t.kind = TyKind::Enum;
    t.name = n;
    t.fieldNames = std::move(values);
    return t;
  }
  static TyInfo makeRecord(const std::string &n, std::vector<std::string> fns,
                            std::vector<TyInfo> fts) {
    TyInfo t;
    t.kind = TyKind::Record;
    t.name = n;
    t.fieldNames = std::move(fns);
    t.elements = std::move(fts);
    return t;
  }

  bool isInteger() const { return kind == TyKind::Integer; }
  bool isUnconstrained() const {
    return kind == TyKind::Integer &&
           constraintKind == ConstraintKind::Unconstrained;
  }
  bool isBits() const { return kind == TyKind::Bits; }
  bool isBit() const { return kind == TyKind::Bit; }
  bool isBitvector() const { return kind == TyKind::Bits || kind == TyKind::Bit; }
  bool isBoolean() const { return kind == TyKind::Boolean; }
  bool isNamed() const { return kind == TyKind::Named; }

  // Effective bitvector width (Bit is Bits(1) for type algebra purposes).
  int64_t effectiveWidth() const {
    if (kind == TyKind::Bit) return 1;
    if (kind == TyKind::Bits) return width;
    return -1;
  }
};

struct FuncSig {
  std::string name;
  std::vector<std::string> typeParamNames;
  std::vector<std::pair<std::string, TyInfo>> args;
  TyInfo returnType;
  const Type *returnTypeAST = nullptr; // original AST type for re-resolution
  bool hasReturn = false;
  bool isAccessor = false;
  bool isPure = false;
  bool isReadonly = false;
};

} // namespace aslkit

#endif // ASLKIT_SEMA_TYPEINFO_H
