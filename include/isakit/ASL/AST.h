//===- AST.h - Typed ASL abstract syntax tree -------------------*- C++ -*-===//
//
// The typed ASL AST produced by aslref and read from its MessagePack
// serialization. The node structure mirrors the AST of herdtools7. All nodes
// are allocated in the arena of a Program and are trivially destructible.
//
//===----------------------------------------------------------------------===//

#ifndef ISAKIT_ASL_AST_H
#define ISAKIT_ASL_AST_H

#include "llvm/ADT/ArrayRef.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/Support/Allocator.h"
#include "llvm/Support/MemoryBuffer.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <type_traits>
#include <utility>
#include <vector>

namespace isakit::asl {

struct Type;
struct Expr;
struct LExpr;
struct Stmt;
struct Decl;

/// A source range with one-based lines and zero-based columns. The file
/// indexes the files of the Program. Nodes inside types and most nodes
/// synthesized by the type checker have no location.
struct Location {
  static constexpr uint32_t noFile = ~0u;
  uint32_t file = noFile;
  int32_t startLine = 0;
  int32_t startCol = 0;
  int32_t endLine = 0;
  int32_t endCol = 0;

  bool isKnown() const { return file != noFile; }
};

enum class SubprogramType : uint8_t { Procedure, Function, Getter, Setter };

enum class Unop : uint8_t { BNot, Neg, Not };

enum class Binop : uint8_t {
  And,
  BAnd,
  BEq,
  BOr,
  Div,
  DivRM,
  Xor,
  Eq,
  Gt,
  Ge,
  Impl,
  Lt,
  Le,
  Mod,
  Sub,
  Mul,
  Ne,
  Or,
  Add,
  Pow,
  RDiv,
  Shl,
  Shr,
  BVConcat,
  StrConcat,
  Bic,
};

/// A literal value. Integers are decimal text, reals are rational text such
/// as 7/2, and bitvectors are their bits from the most significant, without
/// quotes. The reader checks the text of each kind.
struct Literal {
  enum class Kind : uint8_t { Int, Bool, Real, BitVector, String, Label };
  Kind kind = Kind::Int;
  bool boolValue = false;
  llvm::StringRef text;
};

struct Slice {
  enum class Kind : uint8_t { Single, Range, Length, Star };
  Kind kind = Kind::Single;
  /// The index for Single, the high bound for Range, the start for Length,
  /// and the factor for Star.
  const Expr *first = nullptr;
  /// Null for Single, the low bound for Range, and the length otherwise.
  const Expr *second = nullptr;
};

struct Call {
  llvm::StringRef name;
  llvm::ArrayRef<Expr *> params;
  llvm::ArrayRef<Expr *> args;
  SubprogramType callType = SubprogramType::Function;
};

struct Pattern {
  enum class Kind : uint8_t { All, Geq, Leq, Mask, Range, Single };
  Kind kind = Kind::All;
  Location loc;
  Expr *first = nullptr;
  Expr *second = nullptr;
  /// The bits of a mask from the most significant, where x matches either
  /// value.
  llvm::StringRef mask;
};

//===----------------------------------------------------------------------===//
// Types
//===----------------------------------------------------------------------===//

struct Field {
  llvm::StringRef name;
  const Type *type = nullptr;
};

struct BitField {
  enum class Kind : uint8_t { Simple, Nested, Typed };
  Kind kind = Kind::Simple;
  llvm::StringRef name;
  llvm::ArrayRef<Slice> slices;
  llvm::ArrayRef<BitField> nested;
  const Type *type = nullptr;
};

struct IntConstraint {
  bool isRange = false;
  /// The exact value, or the low bound of a range.
  const Expr *low = nullptr;
  const Expr *high = nullptr;
};

/// A type. Types are deduplicated structurally in the type table of the
/// Program, so two types are equal exactly when their pointers are equal.
/// Expressions within a type are shared by every use of the type and carry
/// no source location.
struct Type {
  enum class Kind : uint8_t {
    Int,
    Bits,
    Real,
    String,
    Bool,
    Enum,
    Tuple,
    Array,
    Record,
    Exception,
    Collection,
    Named,
  };
  const Kind kind;

  explicit Type(Kind kind) : kind(kind) {}
};

struct IntType : Type {
  enum class ConstraintKind : uint8_t {
    Unconstrained,
    WellConstrained,
    Pending,
    Parameterized,
  };
  ConstraintKind constraintKind = ConstraintKind::Unconstrained;
  llvm::ArrayRef<IntConstraint> constraints;
  bool precisionLost = false;
  llvm::StringRef parameter;

  IntType() : Type(Kind::Int) {}
  static bool classof(const Type *t) { return t->kind == Kind::Int; }
};

struct BitsType : Type {
  const Expr *width = nullptr;
  llvm::ArrayRef<BitField> bitfields;

  BitsType() : Type(Kind::Bits) {}
  static bool classof(const Type *t) { return t->kind == Kind::Bits; }
};

struct EnumType : Type {
  llvm::ArrayRef<llvm::StringRef> labels;

  EnumType() : Type(Kind::Enum) {}
  static bool classof(const Type *t) { return t->kind == Kind::Enum; }
};

struct TupleType : Type {
  llvm::ArrayRef<const Type *> elements;

  TupleType() : Type(Kind::Tuple) {}
  static bool classof(const Type *t) { return t->kind == Kind::Tuple; }
};

struct ArrayType : Type {
  const Expr *length = nullptr;
  const Type *element = nullptr;

  ArrayType() : Type(Kind::Array) {}
  static bool classof(const Type *t) { return t->kind == Kind::Array; }
};

/// A record, exception, or collection type.
struct StructuredType : Type {
  llvm::ArrayRef<Field> fields;

  explicit StructuredType(Kind kind) : Type(kind) {}
  static bool classof(const Type *t) {
    return t->kind == Kind::Record || t->kind == Kind::Exception ||
           t->kind == Kind::Collection;
  }
};

struct NamedType : Type {
  llvm::StringRef name;

  NamedType() : Type(Kind::Named) {}
  static bool classof(const Type *t) { return t->kind == Kind::Named; }
};

//===----------------------------------------------------------------------===//
// Expressions
//===----------------------------------------------------------------------===//

struct Expr {
  enum class Kind : uint8_t {
    Literal,
    Var,
    ATC,
    Binop,
    Unop,
    Call,
    Slice,
    Cond,
    GetArray,
    GetField,
    GetFields,
    GetCollectionFields,
    GetItem,
    Record,
    Tuple,
    Array,
    Arbitrary,
    Pattern,
  };
  const Kind kind;
  Location loc;
  /// The type inferred by the type checker, or null for expressions the type
  /// checker synthesized without one.
  const Type *type = nullptr;

  explicit Expr(Kind kind) : kind(kind) {}
};

#define ISAKIT_ASL_EXPR(NAME)                                                  \
  NAME##Expr() : Expr(Kind::NAME) {}                                           \
  static bool classof(const Expr *e) { return e->kind == Kind::NAME; }

struct LiteralExpr : Expr {
  Literal value;
  ISAKIT_ASL_EXPR(Literal)
};

struct VarExpr : Expr {
  llvm::StringRef name;
  ISAKIT_ASL_EXPR(Var)
};

/// An asserted type conversion.
struct ATCExpr : Expr {
  Expr *operand = nullptr;
  const Type *target = nullptr;
  ISAKIT_ASL_EXPR(ATC)
};

struct BinopExpr : Expr {
  Binop op = Binop::Add;
  Expr *lhs = nullptr;
  Expr *rhs = nullptr;
  ISAKIT_ASL_EXPR(Binop)
};

struct UnopExpr : Expr {
  Unop op = Unop::Neg;
  Expr *operand = nullptr;
  ISAKIT_ASL_EXPR(Unop)
};

struct CallExpr : Expr {
  Call call;
  ISAKIT_ASL_EXPR(Call)
};

struct SliceExpr : Expr {
  Expr *base = nullptr;
  llvm::ArrayRef<Slice> slices;
  ISAKIT_ASL_EXPR(Slice)
};

struct CondExpr : Expr {
  Expr *cond = nullptr;
  Expr *thenExpr = nullptr;
  Expr *elseExpr = nullptr;
  ISAKIT_ASL_EXPR(Cond)
};

struct GetArrayExpr : Expr {
  Expr *base = nullptr;
  Expr *index = nullptr;
  ISAKIT_ASL_EXPR(GetArray)
};

struct GetFieldExpr : Expr {
  Expr *base = nullptr;
  llvm::StringRef field;
  ISAKIT_ASL_EXPR(GetField)
};

struct GetFieldsExpr : Expr {
  Expr *base = nullptr;
  llvm::ArrayRef<llvm::StringRef> fields;
  ISAKIT_ASL_EXPR(GetFields)
};

struct GetCollectionFieldsExpr : Expr {
  llvm::StringRef collection;
  llvm::ArrayRef<llvm::StringRef> fields;
  ISAKIT_ASL_EXPR(GetCollectionFields)
};

struct GetItemExpr : Expr {
  Expr *base = nullptr;
  int64_t index = 0;
  ISAKIT_ASL_EXPR(GetItem)
};

struct FieldInit {
  llvm::StringRef name;
  Expr *value = nullptr;
};

struct RecordExpr : Expr {
  const Type *recordType = nullptr;
  llvm::ArrayRef<FieldInit> fields;
  ISAKIT_ASL_EXPR(Record)
};

struct TupleExpr : Expr {
  llvm::ArrayRef<Expr *> elements;
  ISAKIT_ASL_EXPR(Tuple)
};

struct ArrayExpr : Expr {
  Expr *length = nullptr;
  Expr *value = nullptr;
  ISAKIT_ASL_EXPR(Array)
};

struct ArbitraryExpr : Expr {
  const Type *valueType = nullptr;
  ISAKIT_ASL_EXPR(Arbitrary)
};

struct PatternExpr : Expr {
  Expr *subject = nullptr;
  llvm::ArrayRef<Pattern> patterns;
  bool negative = false;
  ISAKIT_ASL_EXPR(Pattern)
};

#undef ISAKIT_ASL_EXPR

//===----------------------------------------------------------------------===//
// L-expressions
//===----------------------------------------------------------------------===//

struct LExpr {
  enum class Kind : uint8_t {
    Discard,
    Var,
    Slice,
    SetArray,
    SetField,
    SetFields,
    SetCollectionFields,
    Destructuring,
  };
  const Kind kind;
  Location loc;
  const Type *type = nullptr;

  explicit LExpr(Kind kind) : kind(kind) {}
};

#define ISAKIT_ASL_LEXPR(NAME)                                                 \
  NAME##LExpr() : LExpr(Kind::NAME) {}                                         \
  static bool classof(const LExpr *e) { return e->kind == Kind::NAME; }

struct DiscardLExpr : LExpr {
  ISAKIT_ASL_LEXPR(Discard)
};

struct VarLExpr : LExpr {
  llvm::StringRef name;
  ISAKIT_ASL_LEXPR(Var)
};

struct SliceLExpr : LExpr {
  LExpr *base = nullptr;
  llvm::ArrayRef<Slice> slices;
  ISAKIT_ASL_LEXPR(Slice)
};

struct SetArrayLExpr : LExpr {
  LExpr *base = nullptr;
  Expr *index = nullptr;
  ISAKIT_ASL_LEXPR(SetArray)
};

struct SetFieldLExpr : LExpr {
  LExpr *base = nullptr;
  llvm::StringRef field;
  ISAKIT_ASL_LEXPR(SetField)
};

/// A bit range of a bitvector, given as its low bit and its width.
using BitRange = std::pair<int64_t, int64_t>;

struct SetFieldsLExpr : LExpr {
  LExpr *base = nullptr;
  llvm::ArrayRef<llvm::StringRef> fields;
  llvm::ArrayRef<BitRange> ranges;
  ISAKIT_ASL_LEXPR(SetFields)
};

struct SetCollectionFieldsLExpr : LExpr {
  llvm::StringRef collection;
  llvm::ArrayRef<llvm::StringRef> fields;
  llvm::ArrayRef<BitRange> ranges;
  ISAKIT_ASL_LEXPR(SetCollectionFields)
};

struct DestructuringLExpr : LExpr {
  llvm::ArrayRef<LExpr *> elements;
  ISAKIT_ASL_LEXPR(Destructuring)
};

#undef ISAKIT_ASL_LEXPR

//===----------------------------------------------------------------------===//
// Statements
//===----------------------------------------------------------------------===//

struct Stmt {
  enum class Kind : uint8_t {
    Pass,
    Seq,
    Decl,
    Assign,
    Call,
    Return,
    Cond,
    Assert,
    For,
    While,
    Repeat,
    Throw,
    Try,
    Print,
    Unreachable,
    Pragma,
  };
  const Kind kind;
  Location loc;

  explicit Stmt(Kind kind) : kind(kind) {}
};

#define ISAKIT_ASL_STMT(NAME)                                                  \
  NAME##Stmt() : Stmt(Kind::NAME) {}                                           \
  static bool classof(const Stmt *s) { return s->kind == Kind::NAME; }

struct PassStmt : Stmt {
  ISAKIT_ASL_STMT(Pass)
};

/// A sequence of statements. The sequence [a, b, c] stands for the nested
/// sequence (a, (b, c)), and an element may itself be a sequence.
struct SeqStmt : Stmt {
  llvm::ArrayRef<Stmt *> stmts;
  ISAKIT_ASL_STMT(Seq)
};

struct DeclStmt : Stmt {
  bool isLet = false;
  bool isTuple = false;
  llvm::ArrayRef<llvm::StringRef> names;
  const Type *declType = nullptr;
  Expr *init = nullptr;
  ISAKIT_ASL_STMT(Decl)
};

struct AssignStmt : Stmt {
  LExpr *lhs = nullptr;
  Expr *rhs = nullptr;
  ISAKIT_ASL_STMT(Assign)
};

struct CallStmt : Stmt {
  Call call;
  ISAKIT_ASL_STMT(Call)
};

struct ReturnStmt : Stmt {
  Expr *value = nullptr;
  ISAKIT_ASL_STMT(Return)
};

struct CondBranch {
  Expr *cond = nullptr;
  Stmt *body = nullptr;
};

/// A chain of conditionals. The branches [(c1, s1), (c2, s2)] with else
/// statement e stand for the nested conditional (c1, s1, (c2, s2, e)). The
/// location is that of the first conditional, and the later conditionals
/// have no location of their own.
struct CondStmt : Stmt {
  llvm::ArrayRef<CondBranch> branches;
  Stmt *elseStmt = nullptr;
  ISAKIT_ASL_STMT(Cond)
};

struct AssertStmt : Stmt {
  Expr *cond = nullptr;
  ISAKIT_ASL_STMT(Assert)
};

struct ForStmt : Stmt {
  llvm::StringRef indexName;
  Expr *start = nullptr;
  bool down = false;
  Expr *end = nullptr;
  Stmt *body = nullptr;
  Expr *limit = nullptr;
  ISAKIT_ASL_STMT(For)
};

struct WhileStmt : Stmt {
  Expr *cond = nullptr;
  Expr *limit = nullptr;
  Stmt *body = nullptr;
  ISAKIT_ASL_STMT(While)
};

struct RepeatStmt : Stmt {
  Stmt *body = nullptr;
  Expr *cond = nullptr;
  Expr *limit = nullptr;
  ISAKIT_ASL_STMT(Repeat)
};

struct ThrowStmt : Stmt {
  Expr *value = nullptr;
  /// The name of the exception type, added by the type checker.
  std::optional<llvm::StringRef> exceptionType;
  ISAKIT_ASL_STMT(Throw)
};

struct Catcher {
  std::optional<llvm::StringRef> name;
  llvm::StringRef exceptionType;
  Stmt *body = nullptr;
};

struct TryStmt : Stmt {
  Stmt *body = nullptr;
  llvm::ArrayRef<Catcher> catchers;
  Stmt *otherwise = nullptr;
  ISAKIT_ASL_STMT(Try)
};

struct PrintStmt : Stmt {
  llvm::ArrayRef<Expr *> args;
  bool newline = false;
  bool debug = false;
  ISAKIT_ASL_STMT(Print)
};

struct UnreachableStmt : Stmt {
  ISAKIT_ASL_STMT(Unreachable)
};

struct PragmaStmt : Stmt {
  llvm::StringRef name;
  llvm::ArrayRef<Expr *> args;
  ISAKIT_ASL_STMT(Pragma)
};

#undef ISAKIT_ASL_STMT

//===----------------------------------------------------------------------===//
// Declarations
//===----------------------------------------------------------------------===//

struct Decl {
  enum class Kind : uint8_t { Func, GlobalStorage, Type, Pragma };
  const Kind kind;
  Location loc;

  explicit Decl(Kind kind) : kind(kind) {}
};

struct Parameter {
  llvm::StringRef name;
  const Type *type = nullptr;
};

enum class FuncQualifier : uint8_t { Pure, Readonly, Noreturn };

enum class Override : uint8_t { Impdef, Implementation };

struct FuncDecl : Decl {
  llvm::StringRef name;
  llvm::ArrayRef<Parameter> parameters;
  llvm::ArrayRef<Parameter> args;
  /// The body, or null for a primitive.
  Stmt *body = nullptr;
  /// Whether a primitive has side effects.
  bool primitiveSideEffects = false;
  const Type *returnType = nullptr;
  SubprogramType subprogramType = SubprogramType::Function;
  Expr *recurseLimit = nullptr;
  std::optional<FuncQualifier> qualifier;
  std::optional<Override> override;
  bool builtin = false;

  FuncDecl() : Decl(Kind::Func) {}
  static bool classof(const Decl *d) { return d->kind == Kind::Func; }
};

struct GlobalStorageDecl : Decl {
  enum class Keyword : uint8_t { Constant, Config, Let, Var };
  Keyword keyword = Keyword::Var;
  llvm::StringRef name;
  const Type *declType = nullptr;
  Expr *init = nullptr;

  GlobalStorageDecl() : Decl(Kind::GlobalStorage) {}
  static bool classof(const Decl *d) { return d->kind == Kind::GlobalStorage; }
};

struct TypeDecl : Decl {
  llvm::StringRef name;
  const Type *declType = nullptr;

  TypeDecl() : Decl(Kind::Type) {}
  static bool classof(const Decl *d) { return d->kind == Kind::Type; }
};

struct PragmaDecl : Decl {
  llvm::StringRef name;
  llvm::ArrayRef<Expr *> args;

  PragmaDecl() : Decl(Kind::Pragma) {}
  static bool classof(const Decl *d) { return d->kind == Kind::Pragma; }
};

//===----------------------------------------------------------------------===//
// Program
//===----------------------------------------------------------------------===//

/// The ASL1 language revision a program was type-checked for.
enum class Revision : uint8_t { EAC1, EAC2, Dev };

/// A typed ASL program. It owns the serialized input, which backs every
/// string in the AST, and the arena holding every node.
class Program {
public:
  explicit Program(std::unique_ptr<llvm::MemoryBuffer> input)
      : input(std::move(input)) {}

  llvm::ArrayRef<llvm::StringRef> getFiles() const { return files; }
  llvm::ArrayRef<const Type *> getTypes() const { return types; }
  llvm::ArrayRef<const Decl *> getDecls() const { return decls; }
  const llvm::MemoryBuffer &getInput() const { return *input; }

  template <typename T> T *create() {
    static_assert(std::is_trivially_destructible_v<T>);
    return new (allocator.Allocate<T>()) T();
  }

  template <typename T> T *create(Type::Kind kind) {
    static_assert(std::is_trivially_destructible_v<T>);
    return new (allocator.Allocate<T>()) T(kind);
  }

  template <typename T> llvm::ArrayRef<T> copy(llvm::ArrayRef<T> elements) {
    static_assert(std::is_trivially_destructible_v<T>);
    if (elements.empty())
      return {};
    T *data = allocator.Allocate<T>(elements.size());
    std::uninitialized_copy(elements.begin(), elements.end(), data);
    return llvm::ArrayRef<T>(data, elements.size());
  }

  Revision getRevision() const { return revision; }
  void setRevision(Revision r) { revision = r; }

  void addFile(llvm::StringRef name) { files.push_back(name); }
  void addType(const Type *type) { types.push_back(type); }
  void addDecl(Decl *decl) { decls.push_back(decl); }

private:
  std::unique_ptr<llvm::MemoryBuffer> input;
  Revision revision = Revision::Dev;
  llvm::BumpPtrAllocator allocator;
  std::vector<llvm::StringRef> files;
  std::vector<const Type *> types;
  std::vector<Decl *> decls;
};

} // namespace isakit::asl

#endif // ISAKIT_ASL_AST_H
