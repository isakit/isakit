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

struct TyInfo {
  TyKind kind;
  int64_t width = -1; // Bits: known width, -1 if dynamic
  std::string name;
  std::vector<TyInfo> elements;
  std::vector<std::string> fieldNames;

  static TyInfo makeInteger() { return {TyKind::Integer}; }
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
  bool isBits() const { return kind == TyKind::Bits; }
  bool isBit() const { return kind == TyKind::Bit; }
  bool isBitvector() const { return kind == TyKind::Bits || kind == TyKind::Bit; }
  bool isBoolean() const { return kind == TyKind::Boolean; }
  bool isNamed() const { return kind == TyKind::Named; }
};

struct FuncSig {
  std::string name;
  std::vector<std::string> typeParamNames;
  std::vector<std::pair<std::string, TyInfo>> args;
  TyInfo returnType;
  bool hasReturn = false;
  bool isAccessor = false;
  bool isPure = false;
  bool isReadonly = false;
};

} // namespace aslkit

#endif // ASLKIT_SEMA_TYPEINFO_H
