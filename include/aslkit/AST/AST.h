//===- AST.h - ASL abstract syntax tree -------------------------*- C++ -*-===//

#ifndef ASLKIT_AST_AST_H
#define ASLKIT_AST_AST_H

#include "aslkit/Support/SourceLocation.h"
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace aslkit {

struct Expr;
struct Stmt;
struct Decl;
struct Type;
struct TyInfo;

using ExprPtr = std::unique_ptr<Expr>;
using StmtPtr = std::unique_ptr<Stmt>;
using DeclPtr = std::unique_ptr<Decl>;
using TypePtr = std::unique_ptr<Type>;

//===----------------------------------------------------------------------===//
// Types
//===----------------------------------------------------------------------===//

enum class TypeKind {
  Integer,
  Real,
  String,
  Boolean,
  Bit,
  Bits,
  Named,
  Tuple,
  Array,
  Enumeration,
  Record,
  Exception,
};

struct Type {
  TypeKind kind;
  SourceLocation loc;

  // Integer constraints (for integer{2,4,8} or integer{0..3})
  struct Constraint {
    ExprPtr lo;
    ExprPtr hi; // null for exact constraint
  };
  std::vector<Constraint> constraints;
  bool pendingConstraint = false; // integer{}

  // Bits: expr for width, optional bitfields
  ExprPtr width;

  // Named type
  std::string name;

  // Tuple, record, exception: element types / fields
  std::vector<TypePtr> elements;

  // Record/exception field names
  std::vector<std::string> fieldNames;

  // Array: index expr, element type
  ExprPtr arraySize;
  TypePtr elementType;

  Type(TypeKind kind, SourceLocation loc) : kind(kind), loc(loc) {}
};

//===----------------------------------------------------------------------===//
// Expressions
//===----------------------------------------------------------------------===//

enum class UnaryOp { Neg, Not, BoolNot };

enum class BinaryOp {
  Add, Sub, Mul, Div, DivRM, Mod, Exp,
  Shl, Shr, And, Or, Xor, BoolAnd, BoolOr,
  Implies, Iff, Eq, Ne, Lt, Le, Gt, Ge,
  Concat, Append, In,
};

enum class ExprKind {
  IntLit,
  RealLit,
  BoolLit,
  BitvectorLit,
  MaskLit,
  StringLit,
  Ident,
  Unary,
  Binary,
  Conditional,
  Call,
  Slice,
  ArrayAccess,
  Field,
  AsCast,
  AsConstraint,
  Arbitrary,
  Tuple,
  Record,
  Unknown,
  Paren,
  MaskEq,
  MaskNe,
  InSet,
};

struct Slice {
  ExprPtr lo;
  ExprPtr hi;     // null for single-element
  enum Kind { Single, Range, PlusWidth, StarWidth, UpTo } kind;
};

struct Expr {
  ExprKind kind;
  SourceLocation loc;

  // Literals
  std::string litValue;
  bool boolValue = false;

  // Ident
  std::string name;

  // Unary
  UnaryOp unaryOp;
  ExprPtr operand;

  // Binary
  BinaryOp binaryOp;
  ExprPtr lhs, rhs;

  // Conditional
  ExprPtr cond, thenExpr, elseExpr;

  // Call: name{params}(args)
  std::string callee;
  std::vector<ExprPtr> params;
  std::vector<ExprPtr> args;

  // Slice
  std::vector<Slice> slices;

  // Field access
  std::string fieldName;
  std::vector<std::string> fieldNames; // for .[name, name]

  // As cast / constraint
  TypePtr asType;

  // Tuple, record
  std::vector<ExprPtr> elements;

  // Record field assignments
  std::vector<std::string> assignNames;

  // Mask comparison
  std::string maskValue;

  // Set by type checker
  TyInfo *ty = nullptr;
  bool isSetter = false;

  Expr(ExprKind kind, SourceLocation loc) : kind(kind), loc(loc) {}
};

//===----------------------------------------------------------------------===//
// Statements
//===----------------------------------------------------------------------===//

enum class StmtKind {
  Assign,
  VarDecl,
  ConstDecl,
  LetDecl,
  If,
  Case,
  For,
  While,
  Repeat,
  Return,
  Assert,
  Call,
  Pass,
  Throw,
  Try,
  Print,
  Pragma,
  Unreachable,
};

struct CaseAlt {
  std::vector<ExprPtr> patterns;
  ExprPtr whereClause;
  std::vector<StmtPtr> body;
};

struct Catcher {
  std::string name;
  TypePtr type;
  std::vector<StmtPtr> body;
};

struct Stmt {
  StmtKind kind;
  SourceLocation loc;

  // Assignment: lhs = rhs
  ExprPtr lhs, rhs;

  // Declarations: keyword name : type = expr
  std::string name;
  TypePtr type;
  ExprPtr init;

  // Tuple decl items
  std::vector<std::string> declNames;

  // If
  ExprPtr cond;
  std::vector<StmtPtr> thenBody;
  std::vector<StmtPtr> elseBody;
  // elsif chains stored as nested if in elseBody

  // Case
  ExprPtr caseExpr;
  std::vector<CaseAlt> alts;
  std::vector<StmtPtr> otherwise;

  // For
  std::string forVar;
  ExprPtr forStart, forEnd, forLimit;
  bool forDown = false;
  std::vector<StmtPtr> forBody;

  // While / Repeat
  std::vector<StmtPtr> loopBody;

  // Try
  std::vector<StmtPtr> tryBody;
  std::vector<Catcher> catchers;

  // Call
  std::string callee;
  std::vector<ExprPtr> callParams;
  std::vector<ExprPtr> callArgs;

  // Print
  std::vector<ExprPtr> printArgs;
  bool printLn = false;

  // Pragma
  std::string pragmaName;

  Stmt(StmtKind kind, SourceLocation loc) : kind(kind), loc(loc) {}
};

//===----------------------------------------------------------------------===//
// Declarations
//===----------------------------------------------------------------------===//

enum class DeclKind {
  Func,
  Accessor,
  TypeDecl,
  GlobalVar,
  GlobalConst,
  GlobalLet,
  Config,
  Pragma,
};

enum class Qualifier { None, Pure, Readonly, Noreturn };

struct Param {
  std::string name;
  TypePtr type;
};

struct Decl {
  DeclKind kind;
  SourceLocation loc;

  // Common
  std::string name;
  Qualifier qualifier = Qualifier::None;
  bool isImpdef = false;

  // Func / Accessor
  std::vector<Param> typeParams;
  std::vector<Param> funcArgs;
  TypePtr returnType;
  ExprPtr recurseLimit;
  std::vector<StmtPtr> body;

  // Accessor
  std::string accessorVar;
  TypePtr accessorType;
  std::vector<StmtPtr> getterBody;
  std::vector<StmtPtr> setterBody;
  bool getterReadonly = false;

  // Type declaration
  TypePtr typeExpr;
  std::string subtypeName; // "type X subtypes Y" -> Y

  // Global var/const/let
  TypePtr varType;
  ExprPtr varInit;

  // Source text range (byte offsets into the source buffer, set by parser)
  size_t srcStart = 0;
  size_t srcEnd = 0;

  Decl(DeclKind kind, SourceLocation loc) : kind(kind), loc(loc) {}
};

//===----------------------------------------------------------------------===//
// Specification (top-level)
//===----------------------------------------------------------------------===//

struct Specification {
  std::vector<DeclPtr> decls;
};

} // namespace aslkit

#endif // ASLKIT_AST_AST_H
