//===- AST.h - Typed Intel ISA abstract syntax tree -------------*- C++ -*-===//
//
// The typed AST of Intel's ISA specification language, read from the
// MessagePack serialization of iii-serialize. The node structure mirrors
// isa_ast.ml of isa-tools after type checking, where calls carry explicit type
// arguments and operators are calls. All nodes are allocated in the arena of a
// Program and are trivially destructible.
//
//===----------------------------------------------------------------------===//

#ifndef ISAKIT_INTEL_AST_H
#define ISAKIT_INTEL_AST_H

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

namespace isakit::intel {

struct Type;
struct Expr;
struct LExpr;
struct Stmt;

/// An identifier. Functions have a tag that tells apart the overloads of a
/// name, and print as the name and the tag joined by a dot. Identifiers are
/// interned in the Program, so two are equal exactly when their pointers are
/// equal.
struct Ident {
  llvm::StringRef name;
  std::optional<uint32_t> tag;
};

/// A source position with a one-based line, and a column and an offset in
/// bytes from the start of the line and of the file. The file indexes the
/// files of the Program.
struct Position {
  uint32_t file = 0;
  int32_t line = 0;
  int32_t column = 0;
  int64_t offset = 0;
};

/// A source location. Most locations are ranges. The others mark code that
/// isa-tools generates or that has no source.
struct Location {
  enum class Kind : uint8_t { Unknown, Int, Generated, Range };
  Kind kind = Kind::Unknown;
  /// The bounds of a range.
  Position start;
  Position end;
  /// The description of an Int location.
  llvm::StringRef label;
  /// The location that an Int location refines, which may be null, or that
  /// a Generated location was generated from.
  const Location *inner = nullptr;
};

enum class Binop : uint8_t {
  Eq,
  NtEq,
  Gt,
  GtEq,
  Lt,
  LtEq,
  Plus,
  Minus,
  Multiply,
  Divide,
  Remainder,
  Power,
  ShiftL,
  ShiftR,
  AndThen,
  OrElse,
  Or,
  Xor,
  And,
  Append,
  Dummy,
  Quot,
  Rem,
  DivExact,
  Divrm,
  Mod,
  BoolImplies,
};

enum class Unop : uint8_t { Negate, Not };

/// The exception marker of a function or call: none, `?` for a call that may
/// throw, and `!` for one that always throws.
enum class CanThrow : uint8_t { NoThrow, MayThrow, AlwaysThrow };

/// A literal value. Integers are decimal text.
struct Value {
  enum class Kind : uint8_t {
    Bool,
    Enum,
    Int,
    Bits,
    IntN,
    Mask,
    Slice,
    String,
    Tuple,
  };
  Kind kind = Kind::Int;
  bool boolValue = false;
  /// The label of an enumeration value.
  const Ident *label = nullptr;
  /// The index of an enumeration value.
  int64_t index = 0;
  /// The width of a bitvector, sized integer, or mask.
  int64_t width = 0;
  /// The value of an integer, bitvector, sized integer, or mask, the low bit
  /// of a slice, or the text of a string.
  llvm::StringRef text;
  /// The bits of a mask that must match, or the width of a slice.
  llvm::StringRef second;
  llvm::ArrayRef<Value> elements;
};

struct Slice {
  enum class Kind : uint8_t { Single, HiLo, LoWd, HiWd, Element };
  Kind kind = Kind::Single;
  /// The index for Single, the high bit for HiLo and HiWd, and the low bit
  /// for LoWd and Element.
  const Expr *first = nullptr;
  /// Null for Single, the low bit for HiLo, and the width otherwise.
  const Expr *second = nullptr;
};

struct Pattern {
  enum class Kind : uint8_t { Lit, Const, Wildcard, Tuple, Set, Range, Single };
  Kind kind = Kind::Wildcard;
  Value value;
  const Ident *name = nullptr;
  llvm::ArrayRef<Pattern> elements;
  /// The low bound of a range, or the expression of Single.
  const Expr *first = nullptr;
  const Expr *second = nullptr;
};

/// An argument of a call before type checking, or a type argument of a
/// record, with its optional name.
struct Argument {
  const Ident *name = nullptr;
  Expr *value = nullptr;
};

//===----------------------------------------------------------------------===//
// Types
//===----------------------------------------------------------------------===//

/// A single value or a range of an integer type. Either bound of a range may
/// be null, and the type checker produces ranges without either bound.
struct SetRange {
  bool isRange = false;
  const Expr *low = nullptr;
  const Expr *high = nullptr;
};

/// A named field of a bitvector type, which consists of slices.
struct BitField {
  llvm::ArrayRef<Slice> slices;
  const Ident *name = nullptr;
};

/// The index type of an array: an enumeration, or the integers below a size.
struct IndexType {
  bool isEnum = false;
  const Ident *enumName = nullptr;
  const Expr *size = nullptr;
};

struct Type {
  enum class Kind : uint8_t {
    Integer,
    Bits,
    Constructor,
    OfExpr,
    Array,
    Tuple
  };
  const Kind kind;

  explicit Type(Kind kind) : kind(kind) {}
};

#define ISAKIT_INTEL_TYPE(NAME)                                                \
  NAME##Type() : Type(Kind::NAME) {}                                           \
  static bool classof(const Type *t) { return t->kind == Kind::NAME; }

struct IntegerType : Type {
  /// Whether the type lists its values, which may be none.
  bool constrained = false;
  llvm::ArrayRef<SetRange> ranges;
  ISAKIT_INTEL_TYPE(Integer)
};

struct BitsType : Type {
  const Expr *width = nullptr;
  llvm::ArrayRef<BitField> fields;
  ISAKIT_INTEL_TYPE(Bits)
};

/// A named type applied to its type arguments.
struct ConstructorType : Type {
  const Ident *name = nullptr;
  llvm::ArrayRef<Expr *> args;
  ISAKIT_INTEL_TYPE(Constructor)
};

/// The type of an expression.
struct OfExprType : Type {
  const Expr *expr = nullptr;
  ISAKIT_INTEL_TYPE(OfExpr)
};

struct ArrayType : Type {
  IndexType index;
  const Type *element = nullptr;
  ISAKIT_INTEL_TYPE(Array)
};

struct TupleType : Type {
  llvm::ArrayRef<const Type *> elements;
  ISAKIT_INTEL_TYPE(Tuple)
};

#undef ISAKIT_INTEL_TYPE

//===----------------------------------------------------------------------===//
// Expressions
//===----------------------------------------------------------------------===//

struct Expr {
  enum class Kind : uint8_t {
    If,
    Let,
    Assert,
    Binop,
    Unop,
    Field,
    Fields,
    Slices,
    WithChanges,
    Record,
    ArrayInit,
    In,
    Var,
    Tuple,
    Unknown,
    AsType,
    UApply,
    TApply,
    Concat,
    Array,
    Slice,
    Lit,
  };
  const Kind kind;

  explicit Expr(Kind kind) : kind(kind) {}
};

#define ISAKIT_INTEL_EXPR(NAME)                                                \
  NAME##Expr() : Expr(Kind::NAME) {}                                           \
  static bool classof(const Expr *e) { return e->kind == Kind::NAME; }

struct ElsIfExpr {
  Expr *cond = nullptr;
  Expr *value = nullptr;
};

struct IfExpr : Expr {
  llvm::ArrayRef<ElsIfExpr> branches;
  Expr *elseValue = nullptr;
  ISAKIT_INTEL_EXPR(If)
};

struct LetExpr : Expr {
  const Ident *name = nullptr;
  const Type *type = nullptr;
  Expr *value = nullptr;
  Expr *body = nullptr;
  ISAKIT_INTEL_EXPR(Let)
};

/// An assertion followed by the value of an expression.
struct AssertExpr : Expr {
  Expr *cond = nullptr;
  Expr *value = nullptr;
  Location loc;
  ISAKIT_INTEL_EXPR(Assert)
};

struct BinopExpr : Expr {
  Expr *lhs = nullptr;
  Binop op = Binop::Plus;
  Expr *rhs = nullptr;
  ISAKIT_INTEL_EXPR(Binop)
};

struct UnopExpr : Expr {
  Unop op = Unop::Negate;
  Expr *operand = nullptr;
  ISAKIT_INTEL_EXPR(Unop)
};

struct FieldExpr : Expr {
  Expr *base = nullptr;
  const Ident *field = nullptr;
  ISAKIT_INTEL_EXPR(Field)
};

struct FieldsExpr : Expr {
  Expr *base = nullptr;
  llvm::ArrayRef<const Ident *> fields;
  ISAKIT_INTEL_EXPR(Fields)
};

/// A concatenation of slices of a value of a type.
struct SlicesExpr : Expr {
  const Type *type = nullptr;
  Expr *base = nullptr;
  llvm::ArrayRef<Slice> slices;
  ISAKIT_INTEL_EXPR(Slices)
};

/// The field or slices of a value that a WithChanges expression replaces.
struct Change {
  bool isField = false;
  const Ident *field = nullptr;
  llvm::ArrayRef<Slice> slices;
};

struct ChangeAssign {
  Change change;
  Expr *value = nullptr;
};

/// A copy of a value of a type with some fields or slices replaced.
struct WithChangesExpr : Expr {
  const Type *type = nullptr;
  Expr *base = nullptr;
  llvm::ArrayRef<ChangeAssign> changes;
  ISAKIT_INTEL_EXPR(WithChanges)
};

struct FieldAssign {
  const Ident *field = nullptr;
  Expr *value = nullptr;
};

struct RecordExpr : Expr {
  const Ident *name = nullptr;
  llvm::ArrayRef<Argument> typeArgs;
  llvm::ArrayRef<FieldAssign> fields;
  ISAKIT_INTEL_EXPR(Record)
};

struct ArrayInitExpr : Expr {
  const Type *type = nullptr;
  llvm::ArrayRef<Expr *> elements;
  ISAKIT_INTEL_EXPR(ArrayInit)
};

/// A test of whether a value matches a pattern.
struct InExpr : Expr {
  Expr *operand = nullptr;
  Pattern pattern;
  ISAKIT_INTEL_EXPR(In)
};

struct VarExpr : Expr {
  const Ident *name = nullptr;
  ISAKIT_INTEL_EXPR(Var)
};

struct TupleExpr : Expr {
  llvm::ArrayRef<Expr *> elements;
  ISAKIT_INTEL_EXPR(Tuple)
};

/// An unknown value of a type.
struct UnknownExpr : Expr {
  const Type *type = nullptr;
  ISAKIT_INTEL_EXPR(Unknown)
};

struct AsTypeExpr : Expr {
  Expr *operand = nullptr;
  const Type *type = nullptr;
  ISAKIT_INTEL_EXPR(AsType)
};

/// A call before type checking.
struct UApplyExpr : Expr {
  Expr *callee = nullptr;
  /// Whether the call uses brackets instead of parentheses.
  bool arraySyntax = false;
  llvm::ArrayRef<Argument> args;
  CanThrow throws = CanThrow::NoThrow;
  ISAKIT_INTEL_EXPR(UApply)
};

/// A call with explicit type arguments.
struct TApplyExpr : Expr {
  const Ident *name = nullptr;
  llvm::ArrayRef<Expr *> typeArgs;
  llvm::ArrayRef<Expr *> args;
  CanThrow throws = CanThrow::NoThrow;
  ISAKIT_INTEL_EXPR(TApply)
};

/// A concatenation of bitvectors with their widths.
struct ConcatExpr : Expr {
  llvm::ArrayRef<Expr *> widths;
  llvm::ArrayRef<Expr *> elements;
  ISAKIT_INTEL_EXPR(Concat)
};

struct ArrayExpr : Expr {
  Expr *base = nullptr;
  Expr *index = nullptr;
  ISAKIT_INTEL_EXPR(Array)
};

/// A slice as a value.
struct SliceExpr : Expr {
  Slice slice;
  ISAKIT_INTEL_EXPR(Slice)
};

struct LitExpr : Expr {
  Value value;
  ISAKIT_INTEL_EXPR(Lit)
};

#undef ISAKIT_INTEL_EXPR

//===----------------------------------------------------------------------===//
// L-expressions
//===----------------------------------------------------------------------===//

struct LExpr {
  enum class Kind : uint8_t {
    Wildcard,
    Var,
    Field,
    Fields,
    Slices,
    BitTuple,
    Tuple,
    Array,
    Write,
    ReadWrite,
  };
  const Kind kind;

  explicit LExpr(Kind kind) : kind(kind) {}
};

#define ISAKIT_INTEL_LEXPR(NAME)                                               \
  NAME##LExpr() : LExpr(Kind::NAME) {}                                         \
  static bool classof(const LExpr *l) { return l->kind == Kind::NAME; }

struct WildcardLExpr : LExpr {
  ISAKIT_INTEL_LEXPR(Wildcard)
};

struct VarLExpr : LExpr {
  const Ident *name = nullptr;
  ISAKIT_INTEL_LEXPR(Var)
};

struct FieldLExpr : LExpr {
  LExpr *base = nullptr;
  const Ident *field = nullptr;
  ISAKIT_INTEL_LEXPR(Field)
};

struct FieldsLExpr : LExpr {
  LExpr *base = nullptr;
  llvm::ArrayRef<const Ident *> fields;
  ISAKIT_INTEL_LEXPR(Fields)
};

struct SlicesLExpr : LExpr {
  const Type *type = nullptr;
  LExpr *base = nullptr;
  llvm::ArrayRef<Slice> slices;
  ISAKIT_INTEL_LEXPR(Slices)
};

/// A concatenation of l-expressions with their widths.
struct BitTupleLExpr : LExpr {
  llvm::ArrayRef<Expr *> widths;
  llvm::ArrayRef<LExpr *> elements;
  ISAKIT_INTEL_LEXPR(BitTuple)
};

struct TupleLExpr : LExpr {
  llvm::ArrayRef<LExpr *> elements;
  ISAKIT_INTEL_LEXPR(Tuple)
};

struct ArrayLExpr : LExpr {
  LExpr *base = nullptr;
  Expr *index = nullptr;
  ISAKIT_INTEL_LEXPR(Array)
};

/// A call of a setter.
struct WriteLExpr : LExpr {
  const Ident *setter = nullptr;
  llvm::ArrayRef<Expr *> typeArgs;
  llvm::ArrayRef<Expr *> args;
  CanThrow throws = CanThrow::NoThrow;
  ISAKIT_INTEL_LEXPR(Write)
};

/// A call of a getter followed by a call of a setter, for an assignment to
/// part of the value of a getter.
struct ReadWriteLExpr : LExpr {
  const Ident *getter = nullptr;
  const Ident *setter = nullptr;
  llvm::ArrayRef<Expr *> typeArgs;
  llvm::ArrayRef<Expr *> args;
  CanThrow throws = CanThrow::NoThrow;
  ISAKIT_INTEL_LEXPR(ReadWrite)
};

#undef ISAKIT_INTEL_LEXPR

//===----------------------------------------------------------------------===//
// Statements
//===----------------------------------------------------------------------===//

/// A component of a bit tuple declaration, whose name is null for a
/// wildcard.
struct BitTupleItem {
  const Ident *name = nullptr;
  const Type *type = nullptr;
};

/// The variables that a declaration binds.
struct DeclItem {
  enum class Kind : uint8_t { Var, Tuple, BitTuple, Wildcard };
  Kind kind = Kind::Var;
  const Ident *name = nullptr;
  /// The type of a variable or a wildcard, which may be null.
  const Type *type = nullptr;
  llvm::ArrayRef<DeclItem> elements;
  llvm::ArrayRef<BitTupleItem> fields;
};

/// A list of statements with the location of the list.
struct Block {
  llvm::ArrayRef<Stmt *> stmts;
  Location loc;
};

struct ElsIfStmt {
  Expr *cond = nullptr;
  llvm::ArrayRef<Stmt *> body;
  Location loc;
};

struct Alt {
  llvm::ArrayRef<Pattern> patterns;
  /// The guard, or null.
  Expr *guard = nullptr;
  llvm::ArrayRef<Stmt *> body;
  Location loc;
};

struct Catcher {
  const Ident *name = nullptr;
  const Ident *exceptionType = nullptr;
  llvm::ArrayRef<Stmt *> body;
  Location loc;
};

enum class Direction : uint8_t { Up, Down };

struct Stmt {
  enum class Kind : uint8_t {
    Block,
    VarDecl,
    Assign,
    Return,
    Assert,
    Throw,
    UCall,
    TCall,
    VarDeclsNoInit,
    If,
    Case,
    For,
    While,
    Repeat,
    Try,
  };
  const Kind kind;
  Location loc;

  explicit Stmt(Kind kind) : kind(kind) {}
};

#define ISAKIT_INTEL_STMT(NAME)                                                \
  NAME##Stmt() : Stmt(Kind::NAME) {}                                           \
  static bool classof(const Stmt *s) { return s->kind == Kind::NAME; }

struct BlockStmt : Stmt {
  llvm::ArrayRef<Stmt *> stmts;
  ISAKIT_INTEL_STMT(Block)
};

struct VarDeclStmt : Stmt {
  bool constant = false;
  DeclItem item;
  Expr *init = nullptr;
  ISAKIT_INTEL_STMT(VarDecl)
};

struct AssignStmt : Stmt {
  LExpr *target = nullptr;
  Expr *value = nullptr;
  ISAKIT_INTEL_STMT(Assign)
};

struct ReturnStmt : Stmt {
  Expr *value = nullptr;
  ISAKIT_INTEL_STMT(Return)
};

struct AssertStmt : Stmt {
  Expr *cond = nullptr;
  ISAKIT_INTEL_STMT(Assert)
};

struct ThrowStmt : Stmt {
  Expr *value = nullptr;
  ISAKIT_INTEL_STMT(Throw)
};

/// A procedure call before type checking.
struct UCallStmt : Stmt {
  const Ident *name = nullptr;
  llvm::ArrayRef<Argument> args;
  CanThrow throws = CanThrow::NoThrow;
  ISAKIT_INTEL_STMT(UCall)
};

/// A procedure call with explicit type arguments.
struct TCallStmt : Stmt {
  const Ident *name = nullptr;
  llvm::ArrayRef<Expr *> typeArgs;
  llvm::ArrayRef<Expr *> args;
  CanThrow throws = CanThrow::NoThrow;
  ISAKIT_INTEL_STMT(TCall)
};

struct VarDeclsNoInitStmt : Stmt {
  llvm::ArrayRef<const Ident *> names;
  const Type *type = nullptr;
  ISAKIT_INTEL_STMT(VarDeclsNoInit)
};

struct IfStmt : Stmt {
  llvm::ArrayRef<ElsIfStmt> branches;
  Block elseBlock;
  ISAKIT_INTEL_STMT(If)
};

struct CaseStmt : Stmt {
  Expr *subject = nullptr;
  /// The type of the subject, or null.
  const Type *type = nullptr;
  llvm::ArrayRef<Alt> alts;
  /// The otherwise branch, or null.
  const Block *otherwise = nullptr;
  ISAKIT_INTEL_STMT(Case)
};

struct ForStmt : Stmt {
  const Ident *var = nullptr;
  const Type *type = nullptr;
  Expr *start = nullptr;
  Direction direction = Direction::Up;
  Expr *stop = nullptr;
  llvm::ArrayRef<Stmt *> body;
  ISAKIT_INTEL_STMT(For)
};

struct WhileStmt : Stmt {
  Expr *cond = nullptr;
  llvm::ArrayRef<Stmt *> body;
  ISAKIT_INTEL_STMT(While)
};

struct RepeatStmt : Stmt {
  llvm::ArrayRef<Stmt *> body;
  Expr *cond = nullptr;
  /// The position of the condition.
  Position condPos;
  ISAKIT_INTEL_STMT(Repeat)
};

struct TryStmt : Stmt {
  llvm::ArrayRef<Stmt *> body;
  /// The position of the catch keyword.
  Position catchPos;
  llvm::ArrayRef<Catcher> catchers;
  /// The otherwise branch, or null.
  const Block *otherwise = nullptr;
  ISAKIT_INTEL_STMT(Try)
};

#undef ISAKIT_INTEL_STMT

//===----------------------------------------------------------------------===//
// Declarations
//===----------------------------------------------------------------------===//

/// A type parameter of a function, whose type may be null.
struct TypeParameter {
  const Ident *name = nullptr;
  const Type *type = nullptr;
};

/// An argument of a function with its optional default value.
struct Parameter {
  const Ident *name = nullptr;
  const Type *type = nullptr;
  Expr *defaultValue = nullptr;
};

struct Field {
  const Ident *name = nullptr;
  const Type *type = nullptr;
};

struct FunctionType {
  llvm::ArrayRef<TypeParameter> parameters;
  llvm::ArrayRef<Parameter> args;
  /// The value argument of a setter, whose name is null for other functions.
  const Ident *setterName = nullptr;
  const Type *setterType = nullptr;
  const Type *returnType = nullptr;
  /// Whether the definition uses brackets instead of parentheses.
  bool arraySyntax = false;
  bool isGetterSetter = false;
  CanThrow throws = CanThrow::NoThrow;
  bool isBuiltin = false;
};

/// A type parameter of a function instance, whose value may be null.
struct InstanceParameter {
  const Ident *name = nullptr;
  const Value *value = nullptr;
};

struct FFIParameter {
  const Ident *name = nullptr;
  Value value;
};

struct Decl {
  enum class Kind : uint8_t {
    BuiltinType,
    Forward,
    Record,
    Exception,
    Typedef,
    Enum,
    Var,
    Const,
    FunType,
    FunDefn,
    FunInstance,
    FunFFI,
    VarFFI,
    TypeFFI,
    Operator1,
    Operator2,
    Config,
    Use,
  };
  const Kind kind;
  Location loc;

  explicit Decl(Kind kind) : kind(kind) {}
};

#define ISAKIT_INTEL_DECL(NAME)                                                \
  NAME##Decl() : Decl(Kind::NAME) {}                                           \
  static bool classof(const Decl *d) { return d->kind == Kind::NAME; }

struct BuiltinTypeDecl : Decl {
  const Ident *name = nullptr;
  ISAKIT_INTEL_DECL(BuiltinType)
};

struct ForwardDecl : Decl {
  const Ident *name = nullptr;
  ISAKIT_INTEL_DECL(Forward)
};

struct RecordDecl : Decl {
  const Ident *name = nullptr;
  llvm::ArrayRef<const Ident *> parameters;
  llvm::ArrayRef<Field> fields;
  ISAKIT_INTEL_DECL(Record)
};

struct ExceptionDecl : Decl {
  const Ident *name = nullptr;
  llvm::ArrayRef<Field> fields;
  ISAKIT_INTEL_DECL(Exception)
};

struct TypedefDecl : Decl {
  const Ident *name = nullptr;
  llvm::ArrayRef<const Ident *> parameters;
  const Type *type = nullptr;
  ISAKIT_INTEL_DECL(Typedef)
};

struct EnumDecl : Decl {
  const Ident *name = nullptr;
  llvm::ArrayRef<const Ident *> labels;
  ISAKIT_INTEL_DECL(Enum)
};

struct VarDecl : Decl {
  const Ident *name = nullptr;
  const Type *type = nullptr;
  ISAKIT_INTEL_DECL(Var)
};

struct ConstDecl : Decl {
  const Ident *name = nullptr;
  /// The declared type, or null.
  const Type *type = nullptr;
  Expr *value = nullptr;
  ISAKIT_INTEL_DECL(Const)
};

/// The declaration of a function without its body.
struct FunTypeDecl : Decl {
  const Ident *name = nullptr;
  FunctionType type;
  ISAKIT_INTEL_DECL(FunType)
};

struct FunDefnDecl : Decl {
  const Ident *name = nullptr;
  FunctionType type;
  llvm::ArrayRef<Stmt *> body;
  ISAKIT_INTEL_DECL(FunDefn)
};

struct FunInstanceDecl : Decl {
  const Ident *name = nullptr;
  llvm::ArrayRef<InstanceParameter> parameters;
  ISAKIT_INTEL_DECL(FunInstance)
};

/// A function imported from or exported to foreign code.
struct FunFFIDecl : Decl {
  llvm::StringRef foreignName;
  bool isExport = false;
  const Ident *name = nullptr;
  llvm::ArrayRef<FFIParameter> parameters;
  ISAKIT_INTEL_DECL(FunFFI)
};

struct VarFFIDecl : Decl {
  llvm::StringRef foreignName;
  bool isExport = false;
  const Ident *name = nullptr;
  ISAKIT_INTEL_DECL(VarFFI)
};

struct TypeFFIDecl : Decl {
  llvm::StringRef foreignName;
  bool isExport = false;
  const Ident *name = nullptr;
  ISAKIT_INTEL_DECL(TypeFFI)
};

/// The functions that implement a unary operator.
struct Operator1Decl : Decl {
  Unop op = Unop::Negate;
  llvm::ArrayRef<const Ident *> functions;
  ISAKIT_INTEL_DECL(Operator1)
};

/// The functions that implement a binary operator.
struct Operator2Decl : Decl {
  Binop op = Binop::Plus;
  llvm::ArrayRef<const Ident *> functions;
  ISAKIT_INTEL_DECL(Operator2)
};

struct ConfigDecl : Decl {
  const Ident *name = nullptr;
  const Type *type = nullptr;
  Expr *value = nullptr;
  ISAKIT_INTEL_DECL(Config)
};

/// An alias of a path.
struct UseDecl : Decl {
  const Ident *path = nullptr;
  const Ident *alias = nullptr;
  ISAKIT_INTEL_DECL(Use)
};

#undef ISAKIT_INTEL_DECL

//===----------------------------------------------------------------------===//
// Program
//===----------------------------------------------------------------------===//

/// A typed ISA program. It owns the serialized input, which backs every
/// string in the AST, and the arena holding every node.
class Program {
public:
  explicit Program(std::unique_ptr<llvm::MemoryBuffer> input)
      : input(std::move(input)) {}

  llvm::ArrayRef<llvm::StringRef> getFiles() const { return files; }
  llvm::ArrayRef<const Ident *> getIdents() const { return idents; }
  llvm::ArrayRef<const Decl *> getDecls() const { return decls; }
  const llvm::MemoryBuffer &getInput() const { return *input; }

  template <typename T> T *create() {
    static_assert(std::is_trivially_destructible_v<T>);
    return new (allocator.Allocate<T>()) T();
  }

  template <typename T> llvm::ArrayRef<T> copy(llvm::ArrayRef<T> elements) {
    static_assert(std::is_trivially_destructible_v<T>);
    if (elements.empty())
      return {};
    T *data = allocator.Allocate<T>(elements.size());
    std::uninitialized_copy(elements.begin(), elements.end(), data);
    return llvm::ArrayRef<T>(data, elements.size());
  }

  void addFile(llvm::StringRef name) { files.push_back(name); }
  void addIdent(const Ident *ident) { idents.push_back(ident); }
  void addDecl(Decl *decl) { decls.push_back(decl); }

private:
  std::unique_ptr<llvm::MemoryBuffer> input;
  llvm::BumpPtrAllocator allocator;
  std::vector<llvm::StringRef> files;
  std::vector<const Ident *> idents;
  std::vector<Decl *> decls;
};

} // namespace isakit::intel

#endif // ISAKIT_INTEL_AST_H
