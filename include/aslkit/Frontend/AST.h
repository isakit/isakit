#ifndef ASLKIT_FRONTEND_AST_H
#define ASLKIT_FRONTEND_AST_H

#include "llvm/ADT/SmallVector.h"
#include "llvm/ADT/StringRef.h"
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

/// C++ AST types mirroring the OCaml AST from aslref (herdtools7).

namespace aslkit {
namespace ast {

// Forward declarations.
struct Expr;
struct Ty;
struct Stmt;
struct Pattern;

// ---------------------------------------------------------------------------
// Source positions
// ---------------------------------------------------------------------------

struct Position {
  std::string filename;
  int line = 0;
  int col = 0;
};

using ExprPtr = std::unique_ptr<Expr>;
using TyPtr = std::unique_ptr<Ty>;
using StmtPtr = std::unique_ptr<Stmt>;
using PatternPtr = std::unique_ptr<Pattern>;

// ---------------------------------------------------------------------------
// Operators
// ---------------------------------------------------------------------------

enum class UnOp { BNOT, NEG, NOT };

enum class BinOp {
  AND,
  BAND,
  BEQ,
  BOR,
  DIV,
  DIVRM,
  XOR,
  EQ,
  GT,
  GE,
  IMPL,
  LT,
  LE,
  MOD,
  SUB,
  MUL,
  NE,
  OR,
  ADD,
  POW,
  RDIV,
  SHL,
  SHR,
  BV_CONCAT,
  STR_CONCAT,
  BIC,
};

enum class SubprogramType { Procedure, Function, Getter, Setter };

// ---------------------------------------------------------------------------
// Literals
// ---------------------------------------------------------------------------

struct LitInt {
  std::string value;
};
struct LitBool {
  bool value;
};
struct LitReal {
  std::string value;
};
struct LitBitVector {
  std::string value;
};
struct LitString {
  std::string value;
};
struct LitLabel {
  std::string value;
};

using Literal =
    std::variant<LitInt, LitBool, LitReal, LitBitVector, LitString, LitLabel>;

// ---------------------------------------------------------------------------
// Slices
// ---------------------------------------------------------------------------

struct SliceSingle {
  ExprPtr index;
};
struct SliceRange {
  ExprPtr hi, lo;
};
struct SliceLength {
  ExprPtr start, length;
};
struct SliceStar {
  ExprPtr factor, length;
};

using Slice = std::variant<SliceSingle, SliceRange, SliceLength, SliceStar>;

// ---------------------------------------------------------------------------
// Patterns
// ---------------------------------------------------------------------------

struct PatAll {};
struct PatAny {
  std::vector<PatternPtr> patterns;
};
struct PatGeq {
  ExprPtr expr;
};
struct PatLeq {
  ExprPtr expr;
};
struct PatMask {
  std::string mask;
};
struct PatNot {
  PatternPtr pattern;
};
struct PatRange {
  ExprPtr lo, hi;
};
struct PatSingle {
  ExprPtr expr;
};
struct PatTuple {
  std::vector<PatternPtr> patterns;
};

using PatternDesc = std::variant<PatAll, PatAny, PatGeq, PatLeq, PatMask,
                                 PatNot, PatRange, PatSingle, PatTuple>;

struct Pattern {
  Position posStart, posEnd;
  PatternDesc desc;
};

// ---------------------------------------------------------------------------
// Calls
// ---------------------------------------------------------------------------

struct Call {
  std::string name;
  std::vector<ExprPtr> params;
  std::vector<ExprPtr> args;
  SubprogramType callType;
};

// ---------------------------------------------------------------------------
// Expressions
// ---------------------------------------------------------------------------

struct ELiteral {
  Literal value;
};
struct EVar {
  std::string name;
};
struct EATC {
  ExprPtr expr;
  TyPtr ty;
};
struct EBinop {
  BinOp op;
  ExprPtr lhs, rhs;
};
struct EUnop {
  UnOp op;
  ExprPtr expr;
};
struct ECall {
  Call call;
};
struct ESlice {
  ExprPtr expr;
  std::vector<Slice> slices;
};
struct ECond {
  ExprPtr cond, thenE, elseE;
};
struct EGetArray {
  ExprPtr base, index;
};
struct EGetEnumArray {
  ExprPtr base, index;
};
struct EGetField {
  ExprPtr expr;
  std::string field;
};
struct EGetFields {
  ExprPtr expr;
  std::vector<std::string> fields;
};
struct EGetCollectionFields {
  std::string name;
  std::vector<std::string> fields;
};
struct EGetItem {
  ExprPtr expr;
  int index;
};
struct ERecord {
  TyPtr ty;
  std::vector<std::pair<std::string, ExprPtr>> fields;
};
struct ETuple {
  std::vector<ExprPtr> exprs;
};
struct EArray {
  ExprPtr length, value;
};
struct EEnumArray {
  std::string enumName;
  std::vector<std::string> labels;
  ExprPtr value;
};
struct EArbitrary {
  TyPtr ty;
};
struct EPattern {
  ExprPtr expr;
  PatternPtr pattern;
};

using ExprDesc =
    std::variant<ELiteral, EVar, EATC, EBinop, EUnop, ECall, ESlice, ECond,
                 EGetArray, EGetEnumArray, EGetField, EGetFields,
                 EGetCollectionFields, EGetItem, ERecord, ETuple, EArray,
                 EEnumArray, EArbitrary, EPattern>;

struct Expr {
  Position posStart, posEnd;
  ExprDesc desc;
};

// ---------------------------------------------------------------------------
// Types
// ---------------------------------------------------------------------------

struct IntConstraintExact {
  ExprPtr value;
};
struct IntConstraintRange {
  ExprPtr lo, hi;
};
using IntConstraint = std::variant<IntConstraintExact, IntConstraintRange>;

enum class PrecisionLoss { Full, Lost };

struct CKUnConstrained {};
struct CKWellConstrained {
  std::vector<IntConstraint> constraints;
  PrecisionLoss precision;
};
struct CKPendingConstrained {};
struct CKParameterized {
  std::string name;
};
using ConstraintKind = std::variant<CKUnConstrained, CKWellConstrained,
                                    CKPendingConstrained, CKParameterized>;

struct BitField {
  enum Kind { Simple, Nested, Type } kind;
  std::string name;
  std::vector<Slice> slices;
  std::vector<BitField> nested; // Nested only
  TyPtr ty;                     // Type only
};

struct ArrayLengthExpr {
  ExprPtr length;
};
struct ArrayLengthEnum {
  std::string name;
  std::vector<std::string> labels;
};
using ArrayIndex = std::variant<ArrayLengthExpr, ArrayLengthEnum>;

using Field = std::pair<std::string, TyPtr>;

struct TInt {
  ConstraintKind constraints;
};
struct TBits {
  ExprPtr width;
  std::vector<BitField> fields;
};
struct TReal {};
struct TString {};
struct TBool {};
struct TEnum {
  std::vector<std::string> labels;
};
struct TTuple {
  std::vector<TyPtr> types;
};
struct TArray {
  ArrayIndex index;
  TyPtr elementType;
};
struct TRecord {
  std::vector<Field> fields;
};
struct TException {
  std::vector<Field> fields;
};
struct TCollection {
  std::vector<Field> fields;
};
struct TNamed {
  std::string name;
};

using TypeDesc = std::variant<TInt, TBits, TReal, TString, TBool, TEnum, TTuple,
                              TArray, TRecord, TException, TCollection, TNamed>;

struct Ty {
  Position posStart, posEnd;
  TypeDesc desc;
};

// ---------------------------------------------------------------------------
// L-expressions
// ---------------------------------------------------------------------------

struct LExpr;
using LExprPtr = std::unique_ptr<LExpr>;

struct LEDiscard {};
struct LEVar {
  std::string name;
};
struct LESlice {
  LExprPtr lexpr;
  std::vector<Slice> slices;
};
struct LESetArray {
  LExprPtr lexpr;
  ExprPtr index;
};
struct LESetEnumArray {
  LExprPtr lexpr;
  ExprPtr index;
};
struct LESetField {
  LExprPtr lexpr;
  std::string field;
};
struct LESetFields {
  LExprPtr lexpr;
  std::vector<std::string> fields;
  std::vector<std::pair<int, int>> slices;
};
struct LESetCollectionFields {
  std::string name;
  std::vector<std::string> fields;
  std::vector<std::pair<int, int>> slices;
};
struct LEDestructuring {
  std::vector<LExprPtr> lexprs;
};

using LExprDesc = std::variant<LEDiscard, LEVar, LESlice, LESetArray,
                               LESetEnumArray, LESetField, LESetFields,
                               LESetCollectionFields, LEDestructuring>;

struct LExpr {
  Position posStart, posEnd;
  LExprDesc desc;
};

// ---------------------------------------------------------------------------
// Statements
// ---------------------------------------------------------------------------

enum class DeclKeyword { Var, Let };
enum class ForDirection { Up, Down };

struct LDIVar {
  std::string name;
};
struct LDITuple {
  std::vector<std::string> names;
};
using LocalDeclItem = std::variant<LDIVar, LDITuple>;

struct CaseAlt {
  PatternPtr pattern;
  std::optional<ExprPtr> where;
  StmtPtr stmt;
};

struct Catcher {
  std::optional<std::string> name;
  TyPtr ty;
  StmtPtr stmt;
};

struct SPass {};
struct SSeq {
  StmtPtr s1, s2;
};
struct SDecl {
  DeclKeyword keyword;
  LocalDeclItem item;
  std::optional<TyPtr> ty;
  std::optional<ExprPtr> init;
};
struct SAssign {
  LExprPtr lexpr;
  ExprPtr expr;
};
struct SCall {
  Call call;
};
struct SReturn {
  std::optional<ExprPtr> expr;
};
struct SCond {
  ExprPtr cond;
  StmtPtr thenS, elseS;
};
struct SAssert {
  ExprPtr expr;
};
struct SFor {
  std::string indexName;
  ExprPtr startE;
  ForDirection dir;
  ExprPtr endE;
  StmtPtr body;
  std::optional<ExprPtr> limit;
};
struct SWhile {
  ExprPtr cond;
  std::optional<ExprPtr> limit;
  StmtPtr body;
};
struct SRepeat {
  StmtPtr body;
  ExprPtr cond;
  std::optional<ExprPtr> limit;
};
struct SThrow {
  ExprPtr expr;
  std::optional<TyPtr> ty;
};
struct STry {
  StmtPtr body;
  std::vector<Catcher> catchers;
  std::optional<StmtPtr> otherwise;
};
struct SPrint {
  std::vector<ExprPtr> args;
  bool newline;
  bool debug;
};
struct SUnreachable {};
struct SPragma {
  std::string name;
  std::vector<ExprPtr> args;
};

using StmtDesc = std::variant<SPass, SSeq, SDecl, SAssign, SCall, SReturn,
                              SCond, SAssert, SFor, SWhile, SRepeat, SThrow,
                              STry, SPrint, SUnreachable, SPragma>;

struct Stmt {
  Position posStart, posEnd;
  StmtDesc desc;
};

// ---------------------------------------------------------------------------
// Top-level declarations
// ---------------------------------------------------------------------------

enum class GlobalDeclKeyword { Constant, Config, Let, Var };
enum class FuncQualifier { Pure, Readonly, Noreturn };
enum class OverrideInfo { Impdef, Implementation };

struct SubprogramBodyASL {
  StmtPtr body;
};
struct SubprogramBodyPrimitive {
  bool sideEffecting;
};
using SubprogramBody = std::variant<SubprogramBodyASL, SubprogramBodyPrimitive>;

struct Func {
  std::string name;
  std::vector<std::pair<std::string, std::optional<TyPtr>>> parameters;
  std::vector<std::pair<std::string, TyPtr>> args;
  SubprogramBody body;
  std::optional<TyPtr> returnType;
  SubprogramType subprogramType;
  std::optional<ExprPtr> recurseLimit;
  std::optional<FuncQualifier> qualifier;
  std::optional<OverrideInfo> override;
  bool builtin;
};

struct GlobalStorage {
  GlobalDeclKeyword keyword;
  std::string name;
  std::optional<TyPtr> ty;
  std::optional<ExprPtr> initialValue;
};

struct TypeDecl {
  std::string name;
  TyPtr ty;
  std::optional<std::pair<std::string, std::vector<Field>>> subtype;
};

struct Pragma {
  std::string name;
  std::vector<ExprPtr> args;
};

using DeclDesc = std::variant<Func, GlobalStorage, TypeDecl, Pragma>;

struct Decl {
  Position posStart, posEnd;
  DeclDesc desc;
};

/// A complete ASL program is a list of declarations.
using AST = std::vector<Decl>;

} // namespace ast
} // namespace aslkit

#endif // ASLKIT_FRONTEND_AST_H
