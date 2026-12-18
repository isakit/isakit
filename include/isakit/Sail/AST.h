//===- AST.h - Typed Sail abstract syntax tree ------------------*- C++ -*-===//
//
// The typed Sail AST written by the isakit Sail plugin and read from its
// MessagePack serialization. The node structure mirrors the AST of Sail. All
// nodes are allocated in the arena of a Program and are trivially
// destructible.
//
//===----------------------------------------------------------------------===//

#ifndef ISAKIT_SAIL_AST_H
#define ISAKIT_SAIL_AST_H

#include "llvm/ADT/ArrayRef.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/Support/Allocator.h"
#include "llvm/Support/MemoryBuffer.h"

#include <cstdint>
#include <memory>
#include <type_traits>
#include <vector>

namespace isakit::sail {

struct Type;
struct Nexp;
struct Constraint;
struct Pat;
struct Exp;
struct LExp;
struct Def;

/// A source range with one-based lines and zero-based byte columns. The file
/// indexes the files of the Program.
struct Location {
  static constexpr uint32_t noFile = ~0u;
  uint32_t file = noFile;
  int32_t startLine = 0;
  int32_t startCol = 0;
  int32_t endLine = 0;
  int32_t endCol = 0;

  bool isKnown() const { return file != noFile; }
};

/// An integer of arbitrary size. Values that fit in 63 bits are held in
/// value, and larger ones as decimal text in big.
struct Integer {
  int64_t value = 0;
  llvm::StringRef big;

  bool isBig() const { return !big.empty(); }
};

struct Id {
  enum class Kind : uint8_t { Name, Operator, AndBool, OrBool };
  Kind kind = Kind::Name;
  /// The name, or the operator symbol. Empty for AndBool and OrBool.
  llvm::StringRef name;
};

/// The kind of a type variable.
enum class VarKind : uint8_t { Type, Int, Bool };

struct KindedId {
  VarKind kind = VarKind::Int;
  llvm::StringRef kid;
};

enum class Order : uint8_t { Inc, Dec };

enum class LoopKind : uint8_t { While, Until };

//===----------------------------------------------------------------------===//
// Attributes and annotations
//===----------------------------------------------------------------------===//

struct AttrData;

struct AttrField {
  llvm::StringRef key;
  const AttrData *value = nullptr;
};

/// The JSON-like data of an attribute.
struct AttrData {
  enum class Kind : uint8_t { Object, List, Num, String, Bool };
  Kind kind = Kind::Bool;
  llvm::ArrayRef<AttrField> fields;
  llvm::ArrayRef<const AttrData *> elements;
  Integer num;
  llvm::StringRef string;
  bool boolean = false;
};

struct Attribute {
  llvm::StringRef name;
  /// Null when the attribute has no data.
  const AttrData *data = nullptr;
};

/// The instantiation of a type-kinded type variable.
struct TypeBinding {
  llvm::StringRef kid;
  const Type *type = nullptr;
};

/// What the type checker recorded for a node: its location, its type, the
/// attributes attached by the type checker and rewrites, and the type
/// instantiation of a called function.
struct Annotation {
  Location loc;
  /// Null when the node has no type.
  const Type *type = nullptr;
  llvm::ArrayRef<Attribute> attrs;
  llvm::ArrayRef<TypeBinding> inst;
};

struct DocComment {
  llvm::StringRef contents;
  bool isLine = false;
};

/// The annotation of a definition or of a part of one.
struct DefAnnot {
  Location loc;
  bool hasDoc = false;
  DocComment doc;
  llvm::ArrayRef<Attribute> attrs;
  bool isPrivate = false;
};

//===----------------------------------------------------------------------===//
// Types
//===----------------------------------------------------------------------===//

struct TypeArg {
  enum class Kind : uint8_t { Nexp, Type, Bool };
  Kind kind = Kind::Nexp;
  const Nexp *nexp = nullptr;
  const Type *type = nullptr;
  const Constraint *constraint = nullptr;
};

/// A numeric type expression.
struct Nexp {
  enum class Kind : uint8_t {
    Id,
    Var,
    Constant,
    App,
    If,
    Times,
    Sum,
    Minus,
    Exp,
    Neg
  };
  Kind kind = Kind::Constant;
  /// The identifier of Id, and the function of App.
  Id id;
  llvm::StringRef kid;
  Integer constant;
  llvm::ArrayRef<const Nexp *> args;
  /// The condition of If.
  const Constraint *cond = nullptr;
  /// The operands of Times, Sum, and Minus, the branches of If, and the
  /// operand of Exp and Neg in lhs.
  const Nexp *lhs = nullptr;
  const Nexp *rhs = nullptr;
};

struct Constraint {
  enum class Kind : uint8_t {
    Equal,
    NotEqual,
    Ge,
    Gt,
    Le,
    Lt,
    Set,
    And,
    Or,
    App,
    Id,
    Var,
    True,
    False
  };
  Kind kind = Kind::True;
  /// The operands of Equal and NotEqual.
  const TypeArg *lhsArg = nullptr;
  const TypeArg *rhsArg = nullptr;
  /// The operands of Ge, Gt, Le, and Lt, and the operand of Set in lhsNexp.
  const Nexp *lhsNexp = nullptr;
  const Nexp *rhsNexp = nullptr;
  llvm::ArrayRef<Integer> set;
  /// The operands of And and Or.
  const Constraint *lhs = nullptr;
  const Constraint *rhs = nullptr;
  /// The identifier of Id, and the function of App.
  Id id;
  llvm::ArrayRef<const TypeArg *> args;
  llvm::StringRef kid;
};

/// A type. The plugin deduplicates types structurally, so in its output two
/// types of the type table are equal exactly when their pointers are equal.
/// The reader does not check this. Types share subterms through the table,
/// so a pass over types should memoize its results per type rather than
/// expand them.
struct Type {
  enum class Kind : uint8_t {
    InternalUnknown,
    Id,
    Var,
    Fn,
    Bidir,
    Tuple,
    App,
    Exist
  };
  Kind kind = Kind::Id;
  /// The identifier of Id, and the constructor of App.
  Id id;
  llvm::StringRef kid;
  /// The arguments of Fn, the two sides of Bidir, and the elements of Tuple.
  llvm::ArrayRef<const Type *> types;
  /// The result of Fn and the body of Exist.
  const Type *result = nullptr;
  llvm::ArrayRef<const TypeArg *> args;
  llvm::ArrayRef<KindedId> vars;
  const Constraint *constraint = nullptr;
};

struct QuantItem {
  bool isConstraint = false;
  KindedId var;
  const Constraint *constraint = nullptr;
};

struct TypeScheme {
  llvm::ArrayRef<QuantItem> quant;
  const Type *type = nullptr;
};

//===----------------------------------------------------------------------===//
// Literals and values
//===----------------------------------------------------------------------===//

/// A literal. Hexadecimal and binary literals are their digits from the most
/// significant, in groups separated by underscores, with hexadecimal digits
/// in upper case. A literal of width zero has empty text.
struct Lit {
  enum class Kind : uint8_t { Unit, True, False, Num, Hex, Bin, String, Real };
  Kind kind = Kind::Unit;
  /// The value of Num and the numerator of Real.
  Integer num;
  Integer den;
  llvm::StringRef text;
};

struct Value;

struct ValueField {
  Id id;
  const Value *value = nullptr;
};

/// A value inserted into the AST by rewrites.
struct Value {
  enum class Kind : uint8_t {
    Bitvector,
    Vector,
    List,
    Int,
    Real,
    Bool,
    Tuple,
    Unit,
    String,
    Ref,
    Member,
    Ctor,
    Record
  };
  Kind kind = Kind::Unit;
  /// The bits of Bitvector from the most significant, and the text of
  /// String.
  llvm::StringRef text;
  llvm::ArrayRef<const Value *> elements;
  Integer num;
  Integer den;
  bool boolean = false;
  Id id;
  llvm::ArrayRef<ValueField> fields;
};

struct TypPat {
  enum class Kind : uint8_t { Wild, Var, App };
  Kind kind = Kind::Wild;
  llvm::StringRef kid;
  Id id;
  llvm::ArrayRef<const TypPat *> args;
};

//===----------------------------------------------------------------------===//
// Patterns
//===----------------------------------------------------------------------===//

/// A pattern or a mapping pattern. Mapping patterns use the kinds that
/// correspond to their constructors, and have isMapping set.
struct Pat {
  enum class Kind : uint8_t {
    Lit,
    Wild,
    Or,
    Not,
    As,
    Typ,
    Id,
    Var,
    App,
    Vector,
    VectorConcat,
    VectorSubrange,
    Tuple,
    List,
    Cons,
    StringAppend,
    Struct
  };
  const Kind kind;
  bool isMapping = false;
  Annotation annot;

protected:
  explicit Pat(Kind kind) : kind(kind) {}
};

struct LitPat : Pat {
  Lit lit;
  LitPat() : Pat(Kind::Lit) {}
  static bool classof(const Pat *p) { return p->kind == Kind::Lit; }
};

struct WildPat : Pat {
  WildPat() : Pat(Kind::Wild) {}
  static bool classof(const Pat *p) { return p->kind == Kind::Wild; }
};

/// Or and Cons.
struct BinaryPat : Pat {
  Pat *lhs = nullptr;
  Pat *rhs = nullptr;
  explicit BinaryPat(Kind kind) : Pat(kind) {}
  static bool classof(const Pat *p) {
    return p->kind == Kind::Or || p->kind == Kind::Cons;
  }
};

struct NotPat : Pat {
  Pat *pat = nullptr;
  NotPat() : Pat(Kind::Not) {}
  static bool classof(const Pat *p) { return p->kind == Kind::Not; }
};

struct AsPat : Pat {
  Pat *pat = nullptr;
  Id id;
  AsPat() : Pat(Kind::As) {}
  static bool classof(const Pat *p) { return p->kind == Kind::As; }
};

struct TypPatNode : Pat {
  const Type *type = nullptr;
  Pat *pat = nullptr;
  TypPatNode() : Pat(Kind::Typ) {}
  static bool classof(const Pat *p) { return p->kind == Kind::Typ; }
};

struct IdPat : Pat {
  Id id;
  IdPat() : Pat(Kind::Id) {}
  static bool classof(const Pat *p) { return p->kind == Kind::Id; }
};

struct VarPat : Pat {
  Pat *pat = nullptr;
  const TypPat *typPat = nullptr;
  VarPat() : Pat(Kind::Var) {}
  static bool classof(const Pat *p) { return p->kind == Kind::Var; }
};

struct AppPat : Pat {
  Id id;
  llvm::ArrayRef<Pat *> args;
  AppPat() : Pat(Kind::App) {}
  static bool classof(const Pat *p) { return p->kind == Kind::App; }
};

/// Vector, VectorConcat, Tuple, List, and StringAppend.
struct ListPat : Pat {
  llvm::ArrayRef<Pat *> elements;
  explicit ListPat(Kind kind) : Pat(kind) {}
  static bool classof(const Pat *p) {
    return p->kind == Kind::Vector || p->kind == Kind::VectorConcat ||
           p->kind == Kind::Tuple || p->kind == Kind::List ||
           p->kind == Kind::StringAppend;
  }
};

struct VectorSubrangePat : Pat {
  Id id;
  Integer high;
  Integer low;
  VectorSubrangePat() : Pat(Kind::VectorSubrange) {}
  static bool classof(const Pat *p) { return p->kind == Kind::VectorSubrange; }
};

struct FieldPat {
  Id field;
  Pat *pat = nullptr;
};

struct StructPat : Pat {
  /// Absent for an anonymous struct.
  bool hasName = false;
  Id name;
  llvm::ArrayRef<FieldPat> fields;
  /// Whether the pattern ends with a wildcard for the remaining fields.
  /// Always false for mapping patterns.
  bool wildcard = false;
  StructPat() : Pat(Kind::Struct) {}
  static bool classof(const Pat *p) { return p->kind == Kind::Struct; }
};

//===----------------------------------------------------------------------===//
// Expressions
//===----------------------------------------------------------------------===//

struct Exp {
  enum class Kind : uint8_t {
    Block,
    Id,
    Lit,
    Typ,
    App,
    Tuple,
    If,
    Loop,
    For,
    Vector,
    VectorAppend,
    List,
    Cons,
    Struct,
    StructUpdate,
    Field,
    Match,
    Let,
    Assign,
    Sizeof,
    Return,
    Exit,
    Config,
    Ref,
    Throw,
    Try,
    Assert,
    Var,
    Undef,
    InternalPlet,
    InternalReturn,
    InternalValue,
    InternalAssume,
    Constraint
  };
  const Kind kind;
  Annotation annot;

protected:
  explicit Exp(Kind kind) : kind(kind) {}
};

/// Block, Tuple, Vector, and List.
struct ListExp : Exp {
  llvm::ArrayRef<Exp *> elements;
  explicit ListExp(Kind kind) : Exp(kind) {}
  static bool classof(const Exp *e) {
    return e->kind == Kind::Block || e->kind == Kind::Tuple ||
           e->kind == Kind::Vector || e->kind == Kind::List;
  }
};

/// Id and Ref.
struct IdExp : Exp {
  Id id;
  explicit IdExp(Kind kind) : Exp(kind) {}
  static bool classof(const Exp *e) {
    return e->kind == Kind::Id || e->kind == Kind::Ref;
  }
};

struct LitExp : Exp {
  Lit lit;
  LitExp() : Exp(Kind::Lit) {}
  static bool classof(const Exp *e) { return e->kind == Kind::Lit; }
};

struct TypExp : Exp {
  const Type *type = nullptr;
  Exp *exp = nullptr;
  TypExp() : Exp(Kind::Typ) {}
  static bool classof(const Exp *e) { return e->kind == Kind::Typ; }
};

struct AppExp : Exp {
  Id id;
  llvm::ArrayRef<Exp *> args;
  AppExp() : Exp(Kind::App) {}
  static bool classof(const Exp *e) { return e->kind == Kind::App; }
};

struct IfExp : Exp {
  Exp *cond = nullptr;
  Exp *thenExp = nullptr;
  Exp *elseExp = nullptr;
  IfExp() : Exp(Kind::If) {}
  static bool classof(const Exp *e) { return e->kind == Kind::If; }
};

struct LoopExp : Exp {
  LoopKind loop = LoopKind::While;
  /// The termination measure, or null.
  Exp *measure = nullptr;
  Exp *cond = nullptr;
  Exp *body = nullptr;
  LoopExp() : Exp(Kind::Loop) {}
  static bool classof(const Exp *e) { return e->kind == Kind::Loop; }
};

struct ForExp : Exp {
  Id var;
  Exp *from = nullptr;
  Exp *to = nullptr;
  Exp *step = nullptr;
  Order order = Order::Inc;
  Exp *body = nullptr;
  ForExp() : Exp(Kind::For) {}
  static bool classof(const Exp *e) { return e->kind == Kind::For; }
};

/// VectorAppend, Cons, and Assert, whose rhs is the message.
struct BinaryExp : Exp {
  Exp *lhs = nullptr;
  Exp *rhs = nullptr;
  explicit BinaryExp(Kind kind) : Exp(kind) {}
  static bool classof(const Exp *e) {
    return e->kind == Kind::VectorAppend || e->kind == Kind::Cons ||
           e->kind == Kind::Assert;
  }
};

struct FExp {
  Annotation annot;
  Id field;
  Exp *value = nullptr;
};

struct StructExp : Exp {
  bool hasName = false;
  Id name;
  llvm::ArrayRef<FExp *> fields;
  StructExp() : Exp(Kind::Struct) {}
  static bool classof(const Exp *e) { return e->kind == Kind::Struct; }
};

struct StructUpdateExp : Exp {
  Exp *exp = nullptr;
  llvm::ArrayRef<FExp *> fields;
  StructUpdateExp() : Exp(Kind::StructUpdate) {}
  static bool classof(const Exp *e) { return e->kind == Kind::StructUpdate; }
};

struct FieldExp : Exp {
  Exp *exp = nullptr;
  Id field;
  FieldExp() : Exp(Kind::Field) {}
  static bool classof(const Exp *e) { return e->kind == Kind::Field; }
};

/// A match arm.
struct PExp {
  Annotation annot;
  Pat *pat = nullptr;
  /// The guard, or null.
  Exp *guard = nullptr;
  Exp *body = nullptr;
};

/// Match and Try.
struct MatchExp : Exp {
  Exp *exp = nullptr;
  llvm::ArrayRef<PExp *> arms;
  explicit MatchExp(Kind kind) : Exp(kind) {}
  static bool classof(const Exp *e) {
    return e->kind == Kind::Match || e->kind == Kind::Try;
  }
};

/// Let and InternalPlet.
struct LetExp : Exp {
  Pat *pat = nullptr;
  Exp *value = nullptr;
  Exp *body = nullptr;
  explicit LetExp(Kind kind) : Exp(kind) {}
  static bool classof(const Exp *e) {
    return e->kind == Kind::Let || e->kind == Kind::InternalPlet;
  }
};

struct AssignExp : Exp {
  LExp *lexp = nullptr;
  Exp *value = nullptr;
  AssignExp() : Exp(Kind::Assign) {}
  static bool classof(const Exp *e) { return e->kind == Kind::Assign; }
};

struct SizeofExp : Exp {
  const Nexp *nexp = nullptr;
  SizeofExp() : Exp(Kind::Sizeof) {}
  static bool classof(const Exp *e) { return e->kind == Kind::Sizeof; }
};

/// Return, Exit, Throw, and InternalReturn.
struct UnaryExp : Exp {
  Exp *exp = nullptr;
  explicit UnaryExp(Kind kind) : Exp(kind) {}
  static bool classof(const Exp *e) {
    return e->kind == Kind::Return || e->kind == Kind::Exit ||
           e->kind == Kind::Throw || e->kind == Kind::InternalReturn;
  }
};

/// A read of the configuration at the key, given as its path of components.
struct ConfigExp : Exp {
  llvm::ArrayRef<llvm::StringRef> key;
  ConfigExp() : Exp(Kind::Config) {}
  static bool classof(const Exp *e) { return e->kind == Kind::Config; }
};

struct VarExp : Exp {
  LExp *lexp = nullptr;
  Exp *value = nullptr;
  Exp *body = nullptr;
  VarExp() : Exp(Kind::Var) {}
  static bool classof(const Exp *e) { return e->kind == Kind::Var; }
};

struct UndefExp : Exp {
  UndefExp() : Exp(Kind::Undef) {}
  static bool classof(const Exp *e) { return e->kind == Kind::Undef; }
};

struct InternalValueExp : Exp {
  const Value *value = nullptr;
  InternalValueExp() : Exp(Kind::InternalValue) {}
  static bool classof(const Exp *e) { return e->kind == Kind::InternalValue; }
};

struct InternalAssumeExp : Exp {
  const Constraint *constraint = nullptr;
  Exp *exp = nullptr;
  InternalAssumeExp() : Exp(Kind::InternalAssume) {}
  static bool classof(const Exp *e) { return e->kind == Kind::InternalAssume; }
};

struct ConstraintExp : Exp {
  const Constraint *constraint = nullptr;
  ConstraintExp() : Exp(Kind::Constraint) {}
  static bool classof(const Exp *e) { return e->kind == Kind::Constraint; }
};

//===----------------------------------------------------------------------===//
// L-expressions
//===----------------------------------------------------------------------===//

struct LExp {
  enum class Kind : uint8_t {
    Id,
    Deref,
    Typ,
    Tuple,
    VectorConcat,
    Vector,
    VectorRange,
    Field
  };
  const Kind kind;
  Annotation annot;

protected:
  explicit LExp(Kind kind) : kind(kind) {}
};

struct IdLExp : LExp {
  Id id;
  IdLExp() : LExp(Kind::Id) {}
  static bool classof(const LExp *l) { return l->kind == Kind::Id; }
};

struct DerefLExp : LExp {
  Exp *exp = nullptr;
  DerefLExp() : LExp(Kind::Deref) {}
  static bool classof(const LExp *l) { return l->kind == Kind::Deref; }
};

struct TypLExp : LExp {
  const Type *type = nullptr;
  Id id;
  TypLExp() : LExp(Kind::Typ) {}
  static bool classof(const LExp *l) { return l->kind == Kind::Typ; }
};

/// Tuple and VectorConcat.
struct ListLExp : LExp {
  llvm::ArrayRef<LExp *> elements;
  explicit ListLExp(Kind kind) : LExp(kind) {}
  static bool classof(const LExp *l) {
    return l->kind == Kind::Tuple || l->kind == Kind::VectorConcat;
  }
};

struct VectorLExp : LExp {
  LExp *lexp = nullptr;
  Exp *index = nullptr;
  VectorLExp() : LExp(Kind::Vector) {}
  static bool classof(const LExp *l) { return l->kind == Kind::Vector; }
};

struct VectorRangeLExp : LExp {
  LExp *lexp = nullptr;
  Exp *high = nullptr;
  Exp *low = nullptr;
  VectorRangeLExp() : LExp(Kind::VectorRange) {}
  static bool classof(const LExp *l) { return l->kind == Kind::VectorRange; }
};

struct FieldLExp : LExp {
  LExp *lexp = nullptr;
  Id field;
  FieldLExp() : LExp(Kind::Field) {}
  static bool classof(const LExp *l) { return l->kind == Kind::Field; }
};

//===----------------------------------------------------------------------===//
// Definitions
//===----------------------------------------------------------------------===//

struct Funcl {
  DefAnnot defAnnot;
  Annotation annot;
  Id id;
  PExp *pexp = nullptr;
};

/// A mapping arm, a pattern with an optional guard.
struct MPExp {
  Annotation annot;
  Pat *pat = nullptr;
  Exp *guard = nullptr;
};

struct Mapcl {
  enum class Kind : uint8_t { Bidir, Forwards, Backwards };
  Kind kind = Kind::Bidir;
  DefAnnot defAnnot;
  Annotation annot;
  /// The two sides of Bidir.
  MPExp *left = nullptr;
  MPExp *right = nullptr;
  /// The arm of Forwards and Backwards.
  PExp *pexp = nullptr;
};

struct RecOpt {
  enum class Kind : uint8_t { NonRec, Rec, Measure };
  Kind kind = Kind::NonRec;
  Pat *pat = nullptr;
  Exp *exp = nullptr;
};

struct FunDef {
  Annotation annot;
  RecOpt rec;
  /// The type annotation, or null.
  const TypeScheme *typeAnnot = nullptr;
  llvm::ArrayRef<Funcl *> clauses;
};

struct TypeUnion {
  DefAnnot defAnnot;
  const Type *type = nullptr;
  Id id;
};

struct RecordField {
  DefAnnot defAnnot;
  Id id;
  const Type *type = nullptr;
};

struct EnumMember {
  DefAnnot defAnnot;
  Id id;
};

struct IndexRange {
  enum class Kind : uint8_t { Single, Range, Concat };
  Kind kind = Kind::Single;
  /// The index of Single, and the bounds of Range.
  const Nexp *high = nullptr;
  const Nexp *low = nullptr;
  /// The parts of Concat.
  const IndexRange *lhs = nullptr;
  const IndexRange *rhs = nullptr;
};

struct BitfieldField {
  DefAnnot defAnnot;
  Id id;
  const IndexRange *range = nullptr;
};

struct TypeDef {
  enum class Kind : uint8_t {
    Abbrev,
    Record,
    Variant,
    Enum,
    Abstract,
    Bitfield
  };
  Kind kind = Kind::Abbrev;
  Annotation annot;
  Id id;
  llvm::ArrayRef<QuantItem> quant;
  /// The definition of Abbrev.
  const TypeArg *abbrev = nullptr;
  llvm::ArrayRef<RecordField> fields;
  llvm::ArrayRef<TypeUnion> unions;
  llvm::ArrayRef<EnumMember> members;
  /// Whether a Variant is a newtype. Record and Enum carry a flag that the
  /// Sail frontend sets to false.
  bool flag = false;
  /// The kind of Abstract, and its configuration key, if it has one.
  VarKind abstractKind = VarKind::Int;
  bool hasConfigKey = false;
  llvm::ArrayRef<llvm::StringRef> configKey;
  /// The underlying type and the fields of Bitfield.
  const Type *bitfieldType = nullptr;
  llvm::ArrayRef<BitfieldField> bitfields;
};

struct ExternBinding {
  llvm::StringRef target;
  llvm::StringRef name;
};

struct ValSpec {
  Annotation annot;
  TypeScheme scheme;
  Id id;
  bool isExtern = false;
  bool pure = false;
  llvm::ArrayRef<ExternBinding> bindings;
};

struct Scattered {
  enum class Kind : uint8_t {
    Function,
    Funcl,
    Variant,
    UnionClause,
    InternalUnionRecord,
    Mapping,
    Mapcl,
    Enum,
    EnumClause,
    End
  };
  Kind kind = Kind::End;
  Annotation annot;
  /// The name of the scattered definition, absent for Funcl.
  Id id;
  /// The type annotation of Function and Mapping, or null.
  const TypeScheme *typeAnnot = nullptr;
  Funcl *funcl = nullptr;
  llvm::ArrayRef<QuantItem> quant;
  TypeUnion unionClause;
  /// The record of InternalUnionRecord.
  Id recordId;
  llvm::ArrayRef<RecordField> fields;
  Mapcl *mapcl = nullptr;
  /// The member of EnumClause.
  Id member;
};

struct Subst {
  bool isType = false;
  /// The variable and its instantiation when isType is set.
  llvm::StringRef kid;
  const TypeArg *arg = nullptr;
  /// The two identifiers otherwise.
  Id from;
  Id to;
};

struct LoopMeasure {
  LoopKind loop = LoopKind::While;
  /// The measure, which carries locations but no types or attributes.
  Exp *exp = nullptr;
};

struct Def {
  enum class Kind : uint8_t {
    Type,
    Constraint,
    FunDef,
    MapDef,
    Impl,
    Let,
    Val,
    Outcome,
    Instantiation,
    Fixity,
    Overload,
    Default,
    Scattered,
    Measure,
    LoopMeasures,
    Register,
    InternalMutrec,
    Pragma
  };
  const Kind kind;
  DefAnnot annot;

protected:
  explicit Def(Kind kind) : kind(kind) {}
};

struct TypeDefDef : Def {
  TypeDef *typeDef = nullptr;
  TypeDefDef() : Def(Kind::Type) {}
  static bool classof(const Def *d) { return d->kind == Kind::Type; }
};

struct ConstraintDef : Def {
  const Constraint *constraint = nullptr;
  ConstraintDef() : Def(Kind::Constraint) {}
  static bool classof(const Def *d) { return d->kind == Kind::Constraint; }
};

struct FunDefDef : Def {
  FunDef *funDef = nullptr;
  FunDefDef() : Def(Kind::FunDef) {}
  static bool classof(const Def *d) { return d->kind == Kind::FunDef; }
};

struct MapDef : Def {
  Annotation mapAnnot;
  Id id;
  const TypeScheme *typeAnnot = nullptr;
  llvm::ArrayRef<Mapcl *> clauses;
  MapDef() : Def(Kind::MapDef) {}
  static bool classof(const Def *d) { return d->kind == Kind::MapDef; }
};

struct ImplDef : Def {
  Funcl *funcl = nullptr;
  ImplDef() : Def(Kind::Impl) {}
  static bool classof(const Def *d) { return d->kind == Kind::Impl; }
};

struct LetDef : Def {
  Pat *pat = nullptr;
  Exp *exp = nullptr;
  LetDef() : Def(Kind::Let) {}
  static bool classof(const Def *d) { return d->kind == Kind::Let; }
};

struct ValDef : Def {
  ValSpec *spec = nullptr;
  ValDef() : Def(Kind::Val) {}
  static bool classof(const Def *d) { return d->kind == Kind::Val; }
};

struct OutcomeDef : Def {
  Id id;
  TypeScheme scheme;
  llvm::ArrayRef<QuantItem> params;
  llvm::ArrayRef<Def *> defs;
  OutcomeDef() : Def(Kind::Outcome) {}
  static bool classof(const Def *d) { return d->kind == Kind::Outcome; }
};

struct InstantiationDef : Def {
  Annotation instAnnot;
  Id id;
  llvm::ArrayRef<Subst> substs;
  InstantiationDef() : Def(Kind::Instantiation) {}
  static bool classof(const Def *d) { return d->kind == Kind::Instantiation; }
};

struct FixityDef : Def {
  enum class Prec : uint8_t { Infix, InfixL, InfixR };
  Prec prec = Prec::Infix;
  Integer level;
  Id id;
  FixityDef() : Def(Kind::Fixity) {}
  static bool classof(const Def *d) { return d->kind == Kind::Fixity; }
};

struct OverloadDef : Def {
  Id id;
  llvm::ArrayRef<Id> overloads;
  OverloadDef() : Def(Kind::Overload) {}
  static bool classof(const Def *d) { return d->kind == Kind::Overload; }
};

struct DefaultDef : Def {
  Order order = Order::Dec;
  DefaultDef() : Def(Kind::Default) {}
  static bool classof(const Def *d) { return d->kind == Kind::Default; }
};

struct ScatteredDef : Def {
  Scattered *scattered = nullptr;
  ScatteredDef() : Def(Kind::Scattered) {}
  static bool classof(const Def *d) { return d->kind == Kind::Scattered; }
};

struct MeasureDef : Def {
  Id id;
  Pat *pat = nullptr;
  Exp *exp = nullptr;
  MeasureDef() : Def(Kind::Measure) {}
  static bool classof(const Def *d) { return d->kind == Kind::Measure; }
};

struct LoopMeasuresDef : Def {
  Id id;
  llvm::ArrayRef<LoopMeasure> measures;
  LoopMeasuresDef() : Def(Kind::LoopMeasures) {}
  static bool classof(const Def *d) { return d->kind == Kind::LoopMeasures; }
};

struct RegisterDef : Def {
  Annotation regAnnot;
  const Type *type = nullptr;
  Id id;
  /// The initial value, or null.
  Exp *init = nullptr;
  RegisterDef() : Def(Kind::Register) {}
  static bool classof(const Def *d) { return d->kind == Kind::Register; }
};

struct InternalMutrecDef : Def {
  llvm::ArrayRef<FunDef *> funDefs;
  InternalMutrecDef() : Def(Kind::InternalMutrec) {}
  static bool classof(const Def *d) { return d->kind == Kind::InternalMutrec; }
};

struct PragmaDef : Def {
  llvm::StringRef name;
  bool isStructured = false;
  /// The argument of a line pragma.
  llvm::StringRef line;
  /// The fields of a structured pragma.
  llvm::ArrayRef<AttrField> fields;
  PragmaDef() : Def(Kind::Pragma) {}
  static bool classof(const Def *d) { return d->kind == Kind::Pragma; }
};

//===----------------------------------------------------------------------===//
// Program
//===----------------------------------------------------------------------===//

/// A typed Sail program. It owns the serialized input, which backs every
/// string in the AST, and the arena holding every node.
class Program {
public:
  explicit Program(std::unique_ptr<llvm::MemoryBuffer> input)
      : input(std::move(input)) {}

  llvm::StringRef getSailVersion() const { return sailVersion; }
  llvm::ArrayRef<llvm::StringRef> getFiles() const { return files; }
  llvm::ArrayRef<const Type *> getTypes() const { return types; }
  llvm::ArrayRef<const Def *> getDefs() const { return defs; }
  const llvm::MemoryBuffer &getInput() const { return *input; }

  template <typename T, typename... Args> T *create(Args &&...args) {
    static_assert(std::is_trivially_destructible_v<T>);
    return new (allocator.Allocate<T>()) T(std::forward<Args>(args)...);
  }

  template <typename T> llvm::ArrayRef<T> copy(llvm::ArrayRef<T> elements) {
    static_assert(std::is_trivially_destructible_v<T>);
    if (elements.empty())
      return {};
    T *data = allocator.Allocate<T>(elements.size());
    std::uninitialized_copy(elements.begin(), elements.end(), data);
    return llvm::ArrayRef<T>(data, elements.size());
  }

  void setSailVersion(llvm::StringRef version) { sailVersion = version; }
  void addFile(llvm::StringRef name) { files.push_back(name); }
  void addType(const Type *type) { types.push_back(type); }
  void addDef(Def *def) { defs.push_back(def); }

private:
  std::unique_ptr<llvm::MemoryBuffer> input;
  llvm::StringRef sailVersion;
  llvm::BumpPtrAllocator allocator;
  std::vector<llvm::StringRef> files;
  std::vector<const Type *> types;
  std::vector<Def *> defs;
};

} // namespace isakit::sail

#endif // ISAKIT_SAIL_AST_H
