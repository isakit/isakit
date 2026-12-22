//===- Import.cpp - Import of typed ISA ASTs into MLIR --------------------===//
//
// The module importer declares exception types, globals, and functions, and
// then imports each global initializer and function body with a body
// importer. Statements lower to cf blocks, mutable locals to var locals, and
// every dynamic error to an explicit isa.assert. The operations of the
// standard library that iii implements natively map to operations with the
// preconditions of iii, and other functions without a body stay
// declarations. The type checker of iii does not check integer constraints,
// and its interpreter does not check declared types, so the declared types
// give no facts.
//
// The typed AST of iii has no types on expressions. The importer keeps the
// declared type of every variable, which the type checker always fills in.
//
// A construct that cannot be imported is reported once per body, and the body
// is dropped: a function becomes a declaration and a global yields poison.
//
//===----------------------------------------------------------------------===//

#include "isakit/Intel/Import.h"
#include "isakit/Dialect/AP/AP.h"
#include "isakit/Dialect/ISA/ISA.h"
#include "isakit/Dialect/Var/Var.h"

#include "circt/Dialect/HW/HWOps.h"
#include "mlir/Dialect/Arith/IR/Arith.h"
#include "mlir/Dialect/ControlFlow/IR/ControlFlowOps.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "mlir/Dialect/UB/IR/UBOps.h"
#include "mlir/IR/Builders.h"
#include "mlir/IR/Matchers.h"
#include "llvm/ADT/ScopeExit.h"
#include "llvm/ADT/ScopedHashTable.h"
#include "llvm/ADT/StringSet.h"
#include "llvm/ADT/StringSwitch.h"

#include <deque>

using namespace mlir;
namespace intel = isakit::intel;
namespace ap = isakit::ap;
namespace hw = circt::hw;
namespace ISA = isakit::isa;
namespace var = isakit::var;
using ap::Predicate;
using llvm::APInt;

namespace {

/// The functions of the standard library that iii implements natively and
/// the importer maps to operations.
enum class Primitive {
  None,
  BoolEq,
  BoolNe,
  BoolNot,
  LazyAnd,
  LazyOr,
  StrictAnd,
  StrictOr,
  EnumEq,
  EnumNe,
  IntEq,
  IntNe,
  IntGt,
  IntGe,
  IntLe,
  IntLt,
  IntIsPowerOfTwo,
  IntAdd,
  IntNegate,
  IntSubtract,
  IntShiftLeft,
  IntShiftRight,
  IntMultiply,
  IntPositiveDivide,
  IntPositiveRemainder,
  IntTruncatedDivide,
  IntTruncatedRemainder,
  IntFloorDivide,
  IntFloorRemainder,
  IntCeilingDivide,
  IntCeilingRemainder,
  IntModPowerOfTwo,
  IntAlignDown,
  IntPower2,
  BitsFromInteger,
  BitsInMask,
  BitsNotInMask,
  BitsEq,
  BitsNe,
  BitsAdd,
  BitsSubtract,
  BitsMultiply,
  BitsAnd,
  BitsOr,
  BitsXor,
  BitsNot,
  BitsZero,
  BitsAllOnes,
  BitsShiftLeft,
  BitsShiftRightLogical,
  BitsShiftRightArithmetic,
  BitsPower2,
  BitsMkMask,
  BitsZeroExtend,
  BitsSignExtend,
  BitsRepeat,
  BitsAppend,
  BitsSigned,
  BitsUnsigned,
  PrintIntegerDec,
  PrintString,
  // Functions of the standard library with bodies, which an operation
  // reproduces with the checks of the body, since the specializer splits on
  // their loops, slices at dynamic positions, and conditionals on an amount.
  Unreachable,
  BitsShiftLeftUnrestricted,
  BitsShiftRightLogicalUnrestricted,
  BitsShiftRightArithmeticUnrestricted,
  BitsRotateLeft,
  BitsRotateRight,
  BitsCountLeadingZeroBits,
  BitsCountTrailingZeroBits,
  BitsCountSetBits,
};

Primitive primitiveOf(StringRef name) {
  return llvm::StringSwitch<Primitive>(name)
      .Case("Std::Boolean::Eq", Primitive::BoolEq)
      .Case("Std::Boolean::Ne", Primitive::BoolNe)
      .Case("Std::Boolean::Not", Primitive::BoolNot)
      .Case("Std::Boolean::Lazy_And", Primitive::LazyAnd)
      .Case("Std::Boolean::Lazy_Or", Primitive::LazyOr)
      .Case("Std::Boolean::Strict_And", Primitive::StrictAnd)
      .Case("Std::Boolean::Strict_Or", Primitive::StrictOr)
      .Case("builtin_eq_enum", Primitive::EnumEq)
      .Case("builtin_ne_enum", Primitive::EnumNe)
      .Case("Std::Integer::Eq", Primitive::IntEq)
      .Case("Std::Integer::Ne", Primitive::IntNe)
      .Case("Std::Integer::Gt", Primitive::IntGt)
      .Case("Std::Integer::Ge", Primitive::IntGe)
      .Case("Std::Integer::Le", Primitive::IntLe)
      .Case("Std::Integer::Lt", Primitive::IntLt)
      .Case("Std::Integer::Is_Power_Of_Two", Primitive::IntIsPowerOfTwo)
      .Case("Std::Integer::Add", Primitive::IntAdd)
      .Case("Std::Integer::Negate", Primitive::IntNegate)
      .Case("Std::Integer::Subtract", Primitive::IntSubtract)
      .Case("Std::Integer::Shift_Left", Primitive::IntShiftLeft)
      .Case("Std::Integer::Shift_Right", Primitive::IntShiftRight)
      .Case("Std::Integer::Multiply", Primitive::IntMultiply)
      .Case("Std::Integer::Positive_Divide", Primitive::IntPositiveDivide)
      .Case("Std::Integer::Positive_Remainder", Primitive::IntPositiveRemainder)
      .Case("Std::Integer::Truncated_Divide", Primitive::IntTruncatedDivide)
      .Case("Std::Integer::Truncated_Remainder",
            Primitive::IntTruncatedRemainder)
      .Case("Std::Integer::Floor_Divide", Primitive::IntFloorDivide)
      .Case("Std::Integer::Floor_Remainder", Primitive::IntFloorRemainder)
      .Case("Std::Integer::Ceiling_Divide", Primitive::IntCeilingDivide)
      .Case("Std::Integer::Ceiling_Remainder", Primitive::IntCeilingRemainder)
      .Case("Std::Integer::Mod_Power_Of_Two", Primitive::IntModPowerOfTwo)
      .Case("Std::Integer::Align_Down", Primitive::IntAlignDown)
      .Case("Std::Integer::Power2", Primitive::IntPower2)
      .Case("Std::Bits::From_Integer", Primitive::BitsFromInteger)
      .Case("Std::Bits::In_Mask", Primitive::BitsInMask)
      .Case("Std::Bits::Not_In_Mask", Primitive::BitsNotInMask)
      .Case("Std::Bits::Eq", Primitive::BitsEq)
      .Case("Std::Bits::Ne", Primitive::BitsNe)
      .Case("Std::Bits::Add", Primitive::BitsAdd)
      .Case("Std::Bits::Subtract", Primitive::BitsSubtract)
      .Case("Std::Bits::Multiply", Primitive::BitsMultiply)
      .Case("Std::Bits::And", Primitive::BitsAnd)
      .Case("Std::Bits::Or", Primitive::BitsOr)
      .Case("Std::Bits::Xor", Primitive::BitsXor)
      .Case("Std::Bits::Not", Primitive::BitsNot)
      .Case("Std::Bits::Zero", Primitive::BitsZero)
      .Case("Std::Bits::All_Ones", Primitive::BitsAllOnes)
      .Case("Std::Bits::Shift_Left_Logical_Restricted",
            Primitive::BitsShiftLeft)
      .Case("Std::Bits::Shift_Right_Logical_Restricted",
            Primitive::BitsShiftRightLogical)
      .Case("Std::Bits::Shift_Right_Arithmetic_Restricted",
            Primitive::BitsShiftRightArithmetic)
      .Case("Std::Bits::Power2", Primitive::BitsPower2)
      .Case("Std::Bits::Mk_Mask", Primitive::BitsMkMask)
      .Case("Std::Bits::Zero_Extend", Primitive::BitsZeroExtend)
      .Case("Std::Bits::Sign_Extend", Primitive::BitsSignExtend)
      .Case("Std::Bits::Repeat", Primitive::BitsRepeat)
      .Case("Std::Bits::Append", Primitive::BitsAppend)
      .Case("Std::Bits::Signed", Primitive::BitsSigned)
      .Case("Std::Bits::Unsigned", Primitive::BitsUnsigned)
      .Case("Std::Print::Integer::Dec", Primitive::PrintIntegerDec)
      .Case("Std::Print::String", Primitive::PrintString)
      .Case("Std::Unreachable", Primitive::Unreachable)
      .Case("Std::Bits::Shift_Left_Logical",
            Primitive::BitsShiftLeftUnrestricted)
      .Case("Std::Bits::Shift_Right_Logical",
            Primitive::BitsShiftRightLogicalUnrestricted)
      .Case("Std::Bits::Shift_Right_Arithmetic",
            Primitive::BitsShiftRightArithmeticUnrestricted)
      .Case("Std::Bits::Rotate_Left", Primitive::BitsRotateLeft)
      .Case("Std::Bits::Rotate_Right", Primitive::BitsRotateRight)
      .Case("Std::Bits::Count_Leading_Zero_Bits",
            Primitive::BitsCountLeadingZeroBits)
      .Case("Std::Bits::Count_Trailing_Zero_Bits",
            Primitive::BitsCountTrailingZeroBits)
      .Case("Std::Bits::Count_Set_Bits", Primitive::BitsCountSetBits)
      .Default(Primitive::None);
}

/// Returns the printed form of an identifier: its name, followed by its tag
/// after a dot for a function.
std::string identName(const intel::Ident *x) {
  if (!x->tag)
    return x->name.str();
  return (x->name + "." + Twine(*x->tag)).str();
}

class ModuleImporter;

/// The binding of a name in a body: an SSA value for a constant or an
/// argument, or the reference of a var local, with its declared type.
struct Binding {
  Value value;
  bool isMutable = false;
  const intel::Type *type = nullptr;
};

/// A function of the program: its type, its definition if it has a body, and
/// its declaration in the module, which is null when its signature cannot be
/// converted.
struct Function {
  const intel::FunctionType *type = nullptr;
  const intel::FunDefnDecl *defn = nullptr;
  const intel::Decl *decl = nullptr;
  Primitive primitive = Primitive::None;
  func::FuncOp op;
};

/// A global of the program with its declared type.
struct Global {
  var::GlobalOp op;
  const intel::Type *type = nullptr;
  const intel::Decl *decl = nullptr;
};

/// Imports one body, the body of a function or the initializer of a global.
class BodyImporter {
public:
  BodyImporter(ModuleImporter &module, Region &region, mlir::Location loc);

  void bind(const intel::Ident *name, Value value, bool isMutable,
            const intel::Type *type) {
    vars.insert(name, {value, isMutable, type});
  }

  Value expr(const intel::Expr *e);
  void stmts(ArrayRef<intel::Stmt *> ss);
  Value arbitrary(const intel::Type *type);
  Value exactly(Value integer);
  void checkRanges(Value value, const intel::Type *type);
  Value fail(const Twine &message, Type type = {});
  bool terminated();

  ModuleImporter &m;
  MLIRContext *ctx;
  OpBuilder b;
  Region &region;
  mlir::Location loc;
  bool failed = false;
  /// The declared ranges that unspecified integers keep: none, those of
  /// literals that start with an interval from zero, or all.
  enum class Ranges { None, FromZero, All } integerRanges = Ranges::None;
  /// The number of results of the function being imported.
  unsigned numResults = 0;

private:
  using Scope = llvm::ScopedHashTableScope<const intel::Ident *, Binding>;

  /// Sets the current location for the lifetime of a node being imported.
  class LocGuard {
  public:
    LocGuard(BodyImporter &body, const intel::Location &l);
    ~LocGuard() { body.loc = saved; }

  private:
    BodyImporter &body;
    mlir::Location saved;
  };

  llvm::ScopedHashTable<const intel::Ident *, Binding> vars;
  Scope topScope{vars};
  /// The block handling exceptions raised in the current try body.
  Block *handler = nullptr;
  /// The values of the expressions of the current assignment target, and of
  /// the parts of the target that are read, which are evaluated once even
  /// when the target is read and written.
  DenseMap<const intel::Expr *, Value> targetCache;
  DenseMap<const intel::LExpr *, Value> readCache;
  /// Whether an assignment target is being imported.
  bool inTarget = false;

  Type intType() { return ap::IntType::get(ctx); }
  Type bitsType() { return ap::BitsType::get(ctx); }
  Value intConst(const APInt &value);
  Value intConst(int64_t value) { return intConst(APInt(64, value, true)); }
  Value bigInt(StringRef text);
  Value boolConst(bool value);
  Value icmp(Predicate predicate, Value lhs, Value rhs);
  Value andi(Value lhs, Value rhs);
  Value ori(Value lhs, Value rhs);
  Value noti(Value value);
  Value all(ArrayRef<Value> conditions);
  Value add(Value lhs, Value rhs);
  Value sub(Value lhs, Value rhs);
  Value mul(Value lhs, Value rhs);
  Value neg(Value value);
  Value select(Value cond, Value a, Value b);
  Value width(Value bits);
  Value assumeResult(Value value, const intel::Type *declared,
                     const Function &f, ArrayRef<Value> typeValues);
  void check(Value condition, ISA::ErrorCode code, StringRef message);

  Block *newBlock();
  void ensureOpen();
  void branch(Block *dest, ValueRange args = {});
  void continueAt(Block *block);

  const intel::Type *resolveValueType(const intel::Type *type);
  Value shapeOf(const intel::Type *type, SmallVectorImpl<Value> &shape,
                SmallVectorImpl<int64_t> &ranges);
  bool keepsRanges(const intel::IntegerType *type);
  Value rangesOf(const intel::IntegerType *type, SmallVectorImpl<Value> &shape,
                 SmallVectorImpl<int64_t> &ranges);
  Value arrayLength(const intel::IndexType &index);

  Value literal(const intel::Value &v);
  Value label(const intel::Ident *name);
  Value readVar(const intel::Ident *name);
  void writeVar(const intel::Ident *name, Value value);
  Value equal(Value lhs, Value rhs);
  std::optional<Value> call(const intel::Ident *name,
                            ArrayRef<intel::Expr *> typeArgs,
                            ArrayRef<intel::Expr *> args, Value extra = {},
                            bool target = false);
  Value lazy(Primitive p, ArrayRef<intel::Expr *> args);
  std::optional<Value> primitive(Primitive p, ArrayRef<Value> typeArgs,
                                 ArrayRef<Value> args);
  Value floorDiv(Value x, Value y);
  Value truncDiv(Value x, Value y);
  Value inMask(Value bits, const intel::Value &mask);
  std::pair<Value, Value> slice(const intel::Slice &s);
  Value sliceBound(const intel::Expr *e);
  Value targetExpr(const intel::Expr *e);
  Value sliceValue(Value base, ArrayRef<intel::Slice> slices);
  Value sliceInside(Value bits, Value lo, Value width);
  Value extractBits(Value bits, Value lo, Value width);
  Value insertBits(Value bits, Value lo, Value value);
  Value arrayIndex(Value array, Value index);
  Value arrayGet(Value array, Value index);
  Value fieldOf(Value record, const intel::Ident *field);
  Value concatFields(Value record, ArrayRef<const intel::Ident *> fields);
  Value pattern(Value subject, const intel::Pattern &p);
  Value shortCircuit(size_t n, bool any, function_ref<Value(size_t)> condition);
  Value ifExpr(const intel::IfExpr *e);
  Value record(const intel::RecordExpr *e);
  Value tuple(ArrayRef<Value> elements);
  Value withChanges(const intel::WithChangesExpr *e);
  Value arrayInit(const intel::ArrayInitExpr *e);
  const intel::Ident *exceptionOf(const intel::Expr *e);

  void stmt(const intel::Stmt *s);
  void scopedStmts(ArrayRef<intel::Stmt *> ss);
  void declare(const intel::DeclItem &item, Value value, bool constant);
  void ifStmt(const intel::IfStmt *s);
  void caseStmt(const intel::CaseStmt *s);
  void forStmt(const intel::ForStmt *s);
  void whileStmt(const intel::WhileStmt *s);
  void repeatStmt(const intel::RepeatStmt *s);
  void throwStmt(const intel::ThrowStmt *s);
  void tryStmt(const intel::TryStmt *s);

  void assign(const intel::LExpr *le, Value value);
  Value readLExpr(const intel::LExpr *le);
  Value readLExprOnce(const intel::LExpr *le);
};

class ModuleImporter {
public:
  ModuleImporter(const intel::Program &program, MLIRContext &context,
                 const intel::ImportOptions &options)
      : program(program), context(&context), builder(&context),
        options(options) {}

  intel::ImportResult run();

  mlir::Location location(const intel::Location &l);
  const intel::Type *resolve(const intel::Type *type);
  Type convert(const intel::Type *type);
  const intel::Type *named(const intel::Ident *name);
  bool isBoolean(const intel::Ident *name) const {
    return boolean && name == boolean->name;
  }

  const intel::Program &program;
  MLIRContext *context;
  OpBuilder builder;
  const intel::ImportOptions &options;
  ModuleOp module;
  DenseMap<const intel::Ident *, const intel::Decl *> typeDecls;
  DenseMap<const intel::Ident *, const intel::EnumDecl *> labelEnums;
  const intel::EnumDecl *boolean = nullptr;
  DenseMap<const intel::Ident *, Global> globals;
  DenseMap<const intel::Ident *, Function> functions;
  DenseMap<const intel::Ident *, ISA::ExceptionTypeOp> exceptions;
  unsigned failures = 0;

private:
  llvm::StringSet<> symbols;
  /// Types that name declarations, made for values whose type the AST
  /// does not spell out.
  std::deque<intel::ConstructorType> namedTypes;
  DenseMap<const intel::Ident *, const intel::Type *> namedCache;

  StringAttr uniqueSymbol(StringRef name);
  bool isStdlib(const intel::Decl *d);
  bool isEntryPoint(const intel::Ident *name, const Function &f);
  void declareTypes();
  void declareGlobal(const intel::Decl *d, const intel::Ident *name,
                     const intel::Type *type, var::GlobalKind kind);
  void declareFunction(const intel::Ident *name, Function &f);
  void importGlobal(Global g);
  void importFunction(Function &f);
  bool isRoot(StringRef symbol);
  void importArguments(const Function &f);
};

} // namespace

//===----------------------------------------------------------------------===//
// ModuleImporter
//===----------------------------------------------------------------------===//

mlir::Location ModuleImporter::location(const intel::Location &l) {
  switch (l.kind) {
  case intel::Location::Kind::Range:
    return FileLineColLoc::get(context, program.getFiles()[l.start.file],
                               l.start.line, l.start.column + 1);
  case intel::Location::Kind::Int:
  case intel::Location::Kind::Generated:
    if (l.inner)
      return location(*l.inner);
    return UnknownLoc::get(context);
  case intel::Location::Kind::Unknown:
    break;
  }
  return UnknownLoc::get(context);
}

StringAttr ModuleImporter::uniqueSymbol(StringRef name) {
  std::string candidate = name.str();
  for (unsigned i = 1; !symbols.insert(candidate).second; ++i)
    candidate = (name + "_" + Twine(i)).str();
  return StringAttr::get(context, candidate);
}

/// Returns whether a declaration belongs to the standard library of iii,
/// whose builtins implement the language.
bool ModuleImporter::isStdlib(const intel::Decl *d) {
  if (d->loc.kind != intel::Location::Kind::Range)
    return false;
  return program.getFiles()[d->loc.start.file] == "stdlib.isa";
}

/// Returns whether a function is the entry point that isakit-run runs: a
/// function main with a body, without parameters or arguments, that returns
/// an unconstrained integer.
bool ModuleImporter::isEntryPoint(const intel::Ident *name, const Function &f) {
  if (name->name != "main" || !f.defn || !f.type->parameters.empty() ||
      !f.type->args.empty() || f.type->setterName)
    return false;
  auto *result = dyn_cast<intel::IntegerType>(resolve(f.type->returnType));
  return result && !result->constrained;
}

/// Returns the type that a name declares.
const intel::Type *ModuleImporter::named(const intel::Ident *name) {
  auto it = namedCache.find(name);
  if (it != namedCache.end())
    return it->second;
  intel::ConstructorType &t = namedTypes.emplace_back();
  t.name = name;
  namedCache[name] = &t;
  return &t;
}

/// Follows type definitions to the type they define. Records, exceptions,
/// enumerations, and builtin types stay named.
const intel::Type *ModuleImporter::resolve(const intel::Type *type) {
  for (unsigned depth = 0; type && depth < 64; ++depth) {
    auto *c = dyn_cast<intel::ConstructorType>(type);
    if (!c)
      return type;
    auto *def = dyn_cast_or_null<intel::TypedefDecl>(typeDecls.lookup(c->name));
    if (!def)
      return type;
    type = def->type;
  }
  return nullptr;
}

/// Returns the structure type with the given fields, or a null type if a
/// field type cannot be converted.
static Type structType(MLIRContext *context,
                       ArrayRef<std::pair<StringAttr, Type>> fields) {
  SmallVector<hw::StructType::FieldInfo> infos;
  for (auto [name, type] : fields) {
    if (!type)
      return {};
    infos.push_back({name, type});
  }
  return hw::StructType::get(context, infos);
}

Type ModuleImporter::convert(const intel::Type *type) {
  const intel::Type *t = resolve(type);
  if (!t)
    return {};
  switch (t->kind) {
  case intel::Type::Kind::Integer:
    return ap::IntType::get(context);
  case intel::Type::Kind::Bits:
    return ap::BitsType::get(context);
  case intel::Type::Kind::Tuple: {
    SmallVector<std::pair<StringAttr, Type>> fields;
    for (auto [i, element] :
         llvm::enumerate(cast<intel::TupleType>(t)->elements))
      fields.push_back({StringAttr::get(context, Twine(i)), convert(element)});
    return structType(context, fields);
  }
  case intel::Type::Kind::Array: {
    Type element = convert(cast<intel::ArrayType>(t)->element);
    return element ? ISA::ArrayType::get(context, element) : Type();
  }
  case intel::Type::Kind::Constructor: {
    const intel::Ident *name = cast<intel::ConstructorType>(t)->name;
    if (name->name == "__sint")
      return ap::IntType::get(context);
    const intel::Decl *d = typeDecls.lookup(name);
    if (!d)
      return {};
    if (auto *e = dyn_cast<intel::EnumDecl>(d)) {
      if (e == boolean)
        return IntegerType::get(context, 1);
      SmallVector<Attribute> labels;
      for (const intel::Ident *label : e->labels)
        labels.push_back(StringAttr::get(context, label->name));
      return ISA::EnumType::get(context, StringAttr::get(context, name->name),
                                ArrayAttr::get(context, labels));
    }
    ArrayRef<intel::Field> declared;
    if (auto *r = dyn_cast<intel::RecordDecl>(d))
      declared = r->fields;
    else if (auto *x = dyn_cast<intel::ExceptionDecl>(d))
      declared = x->fields;
    else if (isa<intel::BuiltinTypeDecl>(d) && name->name == "String")
      return ISA::StringType::get(context);
    else
      return {};
    SmallVector<std::pair<StringAttr, Type>> fields;
    for (const intel::Field &field : declared)
      fields.push_back(
          {StringAttr::get(context, field.name->name), convert(field.type)});
    llvm::sort(fields, [](const auto &a, const auto &b) {
      return a.first.getValue() < b.first.getValue();
    });
    return structType(context, fields);
  }
  case intel::Type::Kind::OfExpr:
    break;
  }
  return {};
}

void ModuleImporter::declareTypes() {
  for (const intel::Decl *d : program.getDecls()) {
    const intel::Ident *name = nullptr;
    if (auto *x = dyn_cast<intel::RecordDecl>(d))
      name = x->name;
    else if (auto *x = dyn_cast<intel::ExceptionDecl>(d))
      name = x->name;
    else if (auto *x = dyn_cast<intel::TypedefDecl>(d))
      name = x->name;
    else if (auto *x = dyn_cast<intel::BuiltinTypeDecl>(d))
      name = x->name;
    else if (auto *x = dyn_cast<intel::EnumDecl>(d)) {
      name = x->name;
      for (const intel::Ident *label : x->labels)
        labelEnums[label] = x;
      if (x->name->name == "Boolean" && !x->name->tag)
        boolean = x;
    }
    if (name)
      typeDecls[name] = d;
  }
  for (const intel::Decl *d : program.getDecls()) {
    auto *x = dyn_cast<intel::ExceptionDecl>(d);
    if (!x)
      continue;
    mlir::Location loc = location(d->loc);
    auto payload = dyn_cast_or_null<hw::StructType>(convert(named(x->name)));
    if (!payload) {
      emitError(loc) << "cannot convert the payload of exception "
                     << x->name->name;
      ++failures;
      continue;
    }
    exceptions[x->name] = ISA::ExceptionTypeOp::create(
        builder, loc, uniqueSymbol(identName(x->name)), StringAttr(),
        TypeAttr::get(payload));
  }
}

void ModuleImporter::declareGlobal(const intel::Decl *d,
                                   const intel::Ident *name,
                                   const intel::Type *declared,
                                   var::GlobalKind kind) {
  mlir::Location loc = location(d->loc);
  Type type = convert(declared);
  if (!type) {
    emitError(loc) << "cannot convert the type of global " << identName(name);
    ++failures;
    return;
  }
  auto op = var::GlobalOp::create(
      builder, loc, uniqueSymbol(identName(name)), StringAttr(),
      var::GlobalKindAttr::get(context, kind), TypeAttr::get(type));
  globals[name] = {op, declared, d};
}

void ModuleImporter::declareFunction(const intel::Ident *name, Function &f) {
  mlir::Location loc = location(f.decl->loc);
  const intel::FunctionType &type = *f.type;
  SmallVector<Type> inputs(type.parameters.size(), ap::IntType::get(context));
  for (const intel::Parameter &arg : type.args)
    inputs.push_back(convert(arg.type));
  if (type.setterName)
    inputs.push_back(convert(type.setterType));
  SmallVector<Type> results;
  auto *unit = dyn_cast<intel::TupleType>(resolve(type.returnType));
  if (!unit || !unit->elements.empty())
    results.push_back(convert(type.returnType));
  if (llvm::any_of(inputs, [](Type t) { return !t; }) ||
      llvm::any_of(results, [](Type t) { return !t; })) {
    // A function without a body whose signature names types the IR does not
    // have, such as the RAM of iii, only fails the bodies that call it.
    if (f.defn) {
      emitError(loc) << "cannot convert the signature of " << identName(name);
      ++failures;
    }
    return;
  }
  StringAttr symbol = isEntryPoint(name, f) ? StringAttr::get(context, "main")
                                            : uniqueSymbol(identName(name));
  auto op = func::FuncOp::create(builder, loc, symbol.getValue(),
                                 FunctionType::get(context, inputs, results));
  for (unsigned i = 0; i < type.parameters.size(); ++i)
    op.setArgAttr(i, "isa.parameter", UnitAttr::get(context));
  unsigned i = 0;
  for (const intel::TypeParameter &p : type.parameters)
    op.setArgAttr(i++, "isa.name", StringAttr::get(context, p.name->name));
  for (const intel::Parameter &p : type.args)
    op.setArgAttr(i++, "isa.name", StringAttr::get(context, p.name->name));
  if (type.setterName) {
    op.setArgAttr(i, "isa.name",
                  StringAttr::get(context, type.setterName->name));
    op->setAttr("isa.setter", UnitAttr::get(context));
  }
  if (type.isBuiltin)
    op->setAttr("isa.builtin", UnitAttr::get(context));
  if (!f.defn)
    op.setPrivate();
  f.op = op;
}

void ModuleImporter::importGlobal(Global g) {
  Region &region = g.op.getInitializer();
  region.push_back(new Block());
  BodyImporter body(*this, region, g.op.getLoc());
  body.b.setInsertionPointToEnd(&region.front());
  Type type = g.op.getType();
  Value value;
  if (auto *c = dyn_cast<intel::ConstDecl>(g.decl))
    value = body.expr(c->value);
  else if (auto *c = dyn_cast<intel::ConfigDecl>(g.decl))
    value = body.expr(c->value);
  else {
    // iii starts a variable without an initial value at zero.
    body.integerRanges = BodyImporter::Ranges::FromZero;
    value = body.arbitrary(g.type);
  }
  if (!body.failed && value.getType() != type)
    body.fail("initial value has a different type");
  if (!body.terminated())
    var::YieldOp::create(body.b, body.loc, value);
  if (!body.failed)
    return;
  ++failures;
  region.dropAllReferences();
  region.getBlocks().clear();
  region.push_back(new Block());
  OpBuilder b = OpBuilder::atBlockEnd(&region.front());
  Value poison = ub::PoisonOp::create(b, g.op.getLoc(), type);
  var::YieldOp::create(b, g.op.getLoc(), poison);
}

void ModuleImporter::importFunction(Function &f) {
  func::FuncOp op = f.op;
  const intel::FunctionType &type = *f.type;
  Block *entry = op.addEntryBlock();
  BodyImporter body(*this, op.getBody(), op.getLoc());
  body.numResults = op.getNumResults();
  body.b.setInsertionPointToEnd(entry);
  unsigned numParameters = type.parameters.size();
  for (auto [i, p] : llvm::enumerate(type.parameters))
    body.bind(p.name, entry->getArgument(i), false, p.type);
  for (auto [i, p] : llvm::enumerate(type.args))
    body.bind(p.name, entry->getArgument(numParameters + i), false, p.type);
  if (type.setterName)
    body.bind(type.setterName, entry->getArguments().back(), false,
              type.setterType);
  body.stmts(f.defn->body);
  if (!body.terminated()) {
    if (op.getNumResults() == 0)
      func::ReturnOp::create(body.b, body.loc);
    else
      ISA::UnreachableOp::create(body.b, body.loc,
                                 "end of function without return",
                                 ISA::ErrorCode::UNR);
  }
  if (!body.failed)
    return;
  ++failures;
  op.getBody().dropAllReferences();
  op.getBody().getBlocks().clear();
  op.setPrivate();
}

/// Returns whether a function is a root, or an overload of one, which the
/// type checker tells apart with a tag.
bool ModuleImporter::isRoot(StringRef symbol) {
  return llvm::any_of(options.roots, [&](StringRef root) {
    unsigned tag;
    StringRef rest = symbol;
    return rest.consume_front(root) &&
           (rest.empty() ||
            (rest.consume_front(".") && !rest.getAsInteger(10, tag)));
  });
}

/// Gives a function that takes arguments a function that returns an
/// unspecified value of each of them with the shape its type gives it, which
/// the root names in isa.arguments. The shapes depend on the type parameters,
/// so it takes the parameters and returns them first. The type checker makes an
/// argument that a type refers to a parameter too, whose value the argument
/// has. A function with a type that calls a function or reads a variable gets
/// none.
void ModuleImporter::importArguments(const Function &f) {
  func::FuncOp op = f.op;
  const intel::FunctionType &type = *f.type;
  if (op.getNumArguments() == 0)
    return;
  ScopedDiagnosticHandler quiet(context,
                                [](Diagnostic &) { return success(); });
  unsigned n = type.parameters.size();
  ArrayRef<Type> types = op.getArgumentTypes();
  auto shapes = func::FuncOp::create(
      builder, op.getLoc(),
      uniqueSymbol((op.getSymName() + ".arguments").str()),
      FunctionType::get(context, types.take_front(n), types));
  shapes.setPrivate();
  Block *entry = shapes.addEntryBlock();
  BodyImporter body(*this, shapes.getBody(), op.getLoc());
  body.integerRanges = BodyImporter::Ranges::All;
  body.b.setInsertionPointToEnd(entry);
  SmallVector<Value> values(entry->getArguments());
  for (auto [i, p] : llvm::enumerate(type.parameters))
    body.bind(p.name, entry->getArgument(i), false, p.type);
  for (auto [i, p] : llvm::enumerate(type.parameters))
    if (p.type)
      body.checkRanges(entry->getArgument(i), p.type);
  for (const intel::Parameter &p : type.args) {
    const auto *parameter =
        llvm::find_if(type.parameters, [&](const intel::TypeParameter &q) {
          return q.name == p.name;
        });
    values.push_back(parameter == type.parameters.end()
                         ? body.arbitrary(p.type)
                         : body.exactly(entry->getArgument(
                               parameter - type.parameters.begin())));
  }
  if (type.setterName)
    values.push_back(body.arbitrary(type.setterType));
  WalkResult state = shapes.walk([&](Operation *o) {
    auto ref = dyn_cast<var::GlobalRefOp>(o);
    return isa<func::CallOp>(o) ||
                   (ref && module.lookupSymbol<var::GlobalOp>(ref.getGlobal())
                                   .getKind() == var::GlobalKind::var)
               ? WalkResult::interrupt()
               : WalkResult::advance();
  });
  if (body.failed || state.wasInterrupted()) {
    shapes.erase();
    return;
  }
  func::ReturnOp::create(body.b, body.loc, values);
  op->setAttr("isa.arguments", FlatSymbolRefAttr::get(shapes.getSymNameAttr()));
}

intel::ImportResult ModuleImporter::run() {
  module = ModuleOp::create(UnknownLoc::get(context));
  ISA::setStage(module, ISA::Stage::Dynamic);
  // The step of the SDM writes RIP at the end of every instruction, so the
  // backends treat its roots as those of a Sail specification.
  module->setAttr("isa.frontend", StringAttr::get(context, "intel"));
  builder.setInsertionPointToEnd(module.getBody());
  declareTypes();
  // Only the entry point is named main.
  symbols.insert("main");
  for (const intel::Decl *d : program.getDecls()) {
    if (auto *x = dyn_cast<intel::VarDecl>(d))
      declareGlobal(d, x->name, x->type, var::GlobalKind::var);
    else if (auto *x = dyn_cast<intel::ConstDecl>(d))
      declareGlobal(d, x->name, x->type, var::GlobalKind::constant);
    else if (auto *x = dyn_cast<intel::ConfigDecl>(d))
      declareGlobal(d, x->name, x->type, var::GlobalKind::config);
  }
  // A function has a declaration of its type and, when it has a body, a
  // definition. Functions are declared in source order.
  SmallVector<const intel::Ident *> order;
  for (const intel::Decl *d : program.getDecls()) {
    const intel::Ident *name = nullptr;
    const intel::FunctionType *type = nullptr;
    const intel::FunDefnDecl *defn = nullptr;
    if (auto *x = dyn_cast<intel::FunTypeDecl>(d)) {
      name = x->name;
      type = &x->type;
    } else if (auto *x = dyn_cast<intel::FunDefnDecl>(d)) {
      name = x->name;
      type = &x->type;
      defn = x;
    } else {
      continue;
    }
    auto [it, inserted] = functions.try_emplace(name);
    Function &f = it->second;
    if (inserted)
      order.push_back(name);
    if (!f.type || defn) {
      f.type = type;
      f.decl = d;
    }
    if (defn)
      f.defn = defn;
    // The type checker declares the equality of each enumeration with the
    // enumeration, outside the standard library.
    bool enumEquality =
        name->name == "builtin_eq_enum" || name->name == "builtin_ne_enum";
    if (type->isBuiltin && (isStdlib(d) || enumEquality))
      f.primitive = primitiveOf(name->name);
    // The functions of the standard library with bodies that an operation
    // reproduces.
    if (isStdlib(d) && !type->isBuiltin &&
        primitiveOf(name->name) >= Primitive::Unreachable)
      f.primitive = primitiveOf(name->name);
  }
  auto key = [&](const intel::Ident *name) {
    const intel::Location &l = functions[name].decl->loc;
    bool known = l.kind == intel::Location::Kind::Range;
    return std::make_tuple(known, known ? l.start.file : 0,
                           known ? l.start.offset : 0);
  };
  llvm::stable_sort(order, [&](const intel::Ident *x, const intel::Ident *y) {
    return key(x) < key(y);
  });
  // The functions that map to operations are never called.
  for (const intel::Ident *name : order)
    if (functions[name].primitive == Primitive::None)
      declareFunction(name, functions[name]);
  for (const intel::Decl *d : program.getDecls()) {
    const intel::Ident *name = nullptr;
    if (auto *x = dyn_cast<intel::VarDecl>(d))
      name = x->name;
    else if (auto *x = dyn_cast<intel::ConstDecl>(d))
      name = x->name;
    else if (auto *x = dyn_cast<intel::ConfigDecl>(d))
      name = x->name;
    auto it = name ? globals.find(name) : globals.end();
    if (it != globals.end())
      importGlobal(it->second);
  }
  for (const intel::Ident *name : order) {
    Function &f = functions[name];
    if (f.defn && f.op)
      importFunction(f);
  }
  for (const intel::Ident *name : order)
    if (Function &f = functions[name]; f.op && isRoot(f.op.getSymName()))
      importArguments(f);
  intel::ImportResult result;
  result.module = module;
  result.failures = failures;
  return result;
}

intel::ImportResult intel::importProgram(const Program &program,
                                         MLIRContext &context,
                                         const ImportOptions &options) {
  return ModuleImporter(program, context, options).run();
}

//===----------------------------------------------------------------------===//
// BodyImporter: helpers
//===----------------------------------------------------------------------===//

BodyImporter::BodyImporter(ModuleImporter &module, Region &region,
                           mlir::Location loc)
    : m(module), ctx(module.context), b(module.context), region(region),
      loc(loc) {}

BodyImporter::LocGuard::LocGuard(BodyImporter &body, const intel::Location &l)
    : body(body), saved(body.loc) {
  mlir::Location here = body.m.location(l);
  if (!isa<UnknownLoc>(here))
    body.loc = here;
}

Value BodyImporter::fail(const Twine &message, Type type) {
  if (!failed)
    emitError(loc) << message;
  failed = true;
  return ub::PoisonOp::create(b, loc, type ? type : intType());
}

Value BodyImporter::intConst(const APInt &value) {
  return ap::IntConstantOp::create(b, loc, ap::IntAttr::get(ctx, value));
}

/// Returns the integer of a decimal text with an optional sign.
Value BodyImporter::bigInt(StringRef text) {
  return intConst(APInt(text.size() * 4 + 2, text, 10));
}

Value BodyImporter::boolConst(bool value) {
  return arith::ConstantOp::create(b, loc, b.getBoolAttr(value));
}

Value BodyImporter::icmp(Predicate predicate, Value lhs, Value rhs) {
  return ap::IntCmpOp::create(b, loc, predicate, lhs, rhs);
}

Value BodyImporter::andi(Value lhs, Value rhs) {
  if (matchPattern(lhs, m_One()))
    return rhs;
  if (matchPattern(rhs, m_One()))
    return lhs;
  return arith::AndIOp::create(b, loc, lhs, rhs);
}

Value BodyImporter::ori(Value lhs, Value rhs) {
  if (matchPattern(lhs, m_Zero()))
    return rhs;
  if (matchPattern(rhs, m_Zero()))
    return lhs;
  return arith::OrIOp::create(b, loc, lhs, rhs);
}

Value BodyImporter::noti(Value value) {
  return arith::XOrIOp::create(b, loc, value, boolConst(true));
}

Value BodyImporter::all(ArrayRef<Value> conditions) {
  if (conditions.empty())
    return boolConst(true);
  Value result = conditions.front();
  for (Value c : conditions.drop_front())
    result = andi(result, c);
  return result;
}

Value BodyImporter::add(Value lhs, Value rhs) {
  return ap::IntAddOp::create(b, loc, lhs, rhs);
}

Value BodyImporter::sub(Value lhs, Value rhs) {
  return ap::IntSubOp::create(b, loc, lhs, rhs);
}

Value BodyImporter::mul(Value lhs, Value rhs) {
  return ap::IntMulOp::create(b, loc, lhs, rhs);
}

Value BodyImporter::neg(Value value) {
  return ap::IntNegOp::create(b, loc, value);
}

Value BodyImporter::select(Value cond, Value a, Value c) {
  return arith::SelectOp::create(b, loc, cond, a, c);
}

Value BodyImporter::width(Value bits) {
  return ap::BitsWidthOp::create(b, loc, bits);
}

void BodyImporter::check(Value condition, ISA::ErrorCode code,
                         StringRef message) {
  if (!matchPattern(condition, m_One()))
    ISA::AssertOp::create(b, loc, condition, message, code);
}

Block *BodyImporter::newBlock() {
  auto *block = new Block();
  region.push_back(block);
  return block;
}

bool BodyImporter::terminated() {
  Block *block = b.getInsertionBlock();
  return !block->empty() && block->back().hasTrait<OpTrait::IsTerminator>();
}

/// Starts a new block when the current one has ended, so that statements
/// after a return or a throw are imported into an unreachable block.
void BodyImporter::ensureOpen() {
  if (terminated())
    b.setInsertionPointToEnd(newBlock());
}

void BodyImporter::branch(Block *dest, ValueRange args) {
  if (!terminated())
    cf::BranchOp::create(b, loc, dest, args);
}

/// Continues importing at a join or exit block, which moves after the blocks
/// that branch to it so that blocks appear in source order.
void BodyImporter::continueAt(Block *block) {
  block->moveBefore(&region, region.end());
  b.setInsertionPointToEnd(block);
}

//===----------------------------------------------------------------------===//
// BodyImporter: types and arbitrary values
//===----------------------------------------------------------------------===//

/// Follows type definitions like ModuleImporter::resolve, for a type whose
/// expressions are evaluated. Returns null when a definition has parameters,
/// whose values the importer does not substitute.
const intel::Type *BodyImporter::resolveValueType(const intel::Type *type) {
  for (unsigned depth = 0; type && depth < 64; ++depth) {
    auto *c = dyn_cast<intel::ConstructorType>(type);
    if (!c)
      return type;
    auto *def =
        dyn_cast_or_null<intel::TypedefDecl>(m.typeDecls.lookup(c->name));
    if (!def)
      return type;
    if (!def->parameters.empty())
      return nullptr;
    type = def->type;
  }
  return nullptr;
}

/// Evaluates the length of an array, which is the number of labels when its
/// index is an enumeration.
Value BodyImporter::arrayLength(const intel::IndexType &index) {
  if (!index.isEnum)
    return expr(index.size);
  auto *e =
      dyn_cast_or_null<intel::EnumDecl>(m.typeDecls.lookup(index.enumName));
  if (!e)
    return fail("unknown enumeration " + index.enumName->name);
  return intConst(e->labels.size());
}

/// Creates an unspecified value of a type, after checking that the type has
/// a value.
Value BodyImporter::arbitrary(const intel::Type *type) {
  Type converted = m.convert(type);
  if (!converted)
    return fail("cannot convert the type of an unknown value");
  SmallVector<Value> shape;
  SmallVector<int64_t> ranges;
  Value nonEmpty = shapeOf(type, shape, ranges);
  check(nonEmpty, ISA::ErrorCode::AET, "unknown value of an empty type");
  return ISA::ArbitraryOp::create(
      b, loc, converted, shape,
      ranges.empty() ? DenseI64ArrayAttr() : b.getDenseI64ArrayAttr(ranges));
}

/// Returns an unspecified integer whose range is the value of another one.
Value BodyImporter::exactly(Value integer) {
  return ISA::ArbitraryOp::create(b, loc, intType(),
                                  ValueRange{integer, integer},
                                  b.getDenseI64ArrayAttr({1}));
}

/// Checks that an integer is in the ranges of its type.
void BodyImporter::checkRanges(Value value, const intel::Type *type) {
  // The ranges of a type definition refer to its own parameters.
  if (auto *c = dyn_cast<intel::ConstructorType>(type))
    if (auto *def =
            dyn_cast_or_null<intel::TypedefDecl>(m.typeDecls.lookup(c->name));
        def && def->parameters.size() == c->args.size()) {
      SmallVector<Value> args;
      for (const intel::Expr *arg : c->args)
        args.push_back(expr(arg));
      Scope scope(vars);
      for (auto [param, arg] : llvm::zip(def->parameters, args))
        bind(param, arg, false, nullptr);
      return checkRanges(value, def->type);
    }
  auto *integer = dyn_cast_or_null<intel::IntegerType>(m.resolve(type));
  if (!integer || !integer->constrained)
    return;
  Value found = boolConst(false);
  for (const intel::SetRange &r : integer->ranges) {
    if (!r.isRange) {
      found = ori(found, icmp(Predicate::eq, value, expr(r.low)));
      continue;
    }
    Value inside = boolConst(true);
    if (r.low)
      inside = andi(inside, icmp(Predicate::ge, value, expr(r.low)));
    if (r.high)
      inside = andi(inside, icmp(Predicate::le, value, expr(r.high)));
    found = ori(found, inside);
  }
  check(found, ISA::ErrorCode::AET, "integer outside its type");
}

/// Returns whether unspecified integers of a type keep its ranges, as
/// integerRanges selects. An integer without ranges or with an open one has
/// none.
bool BodyImporter::keepsRanges(const intel::IntegerType *type) {
  if (integerRanges == Ranges::None || type->ranges.empty())
    return false;
  auto literal = [](const intel::Expr *e) -> const intel::Value * {
    auto *l = dyn_cast<intel::LitExpr>(e);
    return l && l->value.kind == intel::Value::Kind::Int ? &l->value : nullptr;
  };
  for (const intel::SetRange &r : type->ranges) {
    if (!r.low || (r.isRange && !r.high))
      return false;
    if (integerRanges == Ranges::FromZero &&
        (!literal(r.low) || (r.isRange && !literal(r.high))))
      return false;
  }
  if (integerRanges == Ranges::All)
    return true;
  const intel::SetRange &first = type->ranges.front();
  return literal(first.low)->text == "0" &&
         (!first.isRange || !literal(first.high)->text.starts_with("-"));
}

/// Evaluates the ranges of an integer type for isa.arbitrary, and returns
/// whether it has a value. An integer that does not keep its ranges is
/// unconstrained, and iii takes an unknown integer as zero whatever its
/// declared type.
Value BodyImporter::rangesOf(const intel::IntegerType *type,
                             SmallVectorImpl<Value> &shape,
                             SmallVectorImpl<int64_t> &ranges) {
  if (!keepsRanges(type)) {
    ranges.push_back(0);
    return boolConst(true);
  }
  Value nonEmpty = boolConst(false);
  for (const intel::SetRange &r : type->ranges) {
    Value low = expr(r.low);
    Value high = r.isRange ? expr(r.high) : low;
    shape.append({low, high});
    nonEmpty = ori(nonEmpty, icmp(Predicate::le, low, high));
  }
  ranges.push_back(type->ranges.size());
  return nonEmpty;
}

/// Evaluates the shape of a type for isa.arbitrary, in its operand order,
/// and returns whether the type has a value.
Value BodyImporter::shapeOf(const intel::Type *type,
                            SmallVectorImpl<Value> &shape,
                            SmallVectorImpl<int64_t> &ranges) {
  // The expressions of a type definition refer to its own parameters, which
  // the arguments of the use give, and not to those of an enclosing type.
  if (auto *c = dyn_cast_or_null<intel::ConstructorType>(type))
    if (auto *def =
            dyn_cast_or_null<intel::TypedefDecl>(m.typeDecls.lookup(c->name));
        def) {
      if (def->parameters.size() != c->args.size())
        return fail("type with a wrong number of arguments", b.getI1Type());
      SmallVector<Value> args;
      for (const intel::Expr *arg : c->args)
        args.push_back(expr(arg));
      Scope scope(vars);
      for (auto [param, arg] : llvm::zip(def->parameters, args))
        bind(param, arg, false, nullptr);
      return shapeOf(def->type, shape, ranges);
    }
  const intel::Type *t = m.resolve(type);
  if (!t)
    return boolConst(true);
  if (auto *integer = dyn_cast<intel::IntegerType>(t))
    return rangesOf(integer, shape, ranges);
  if (auto *bits = dyn_cast<intel::BitsType>(t)) {
    Value w = expr(bits->width);
    shape.push_back(w);
    return icmp(Predicate::ge, w, intConst(0));
  }
  if (auto *array = dyn_cast<intel::ArrayType>(t)) {
    Value length = arrayLength(array->index);
    shape.push_back(length);
    Value nonNegative = icmp(Predicate::ge, length, intConst(0));
    Value element = shapeOf(array->element, shape, ranges);
    Value empty = icmp(Predicate::eq, length, intConst(0));
    return andi(nonNegative, ori(empty, element));
  }
  SmallVector<std::pair<StringRef, const intel::Type *>> components;
  if (auto *tuple = dyn_cast<intel::TupleType>(t)) {
    for (const intel::Type *element : tuple->elements)
      components.push_back({"", element});
  }
  // The field types of a record refer to its parameters, which the record
  // type gives as arguments.
  Scope scope(vars);
  if (auto *c = dyn_cast<intel::ConstructorType>(t)) {
    const intel::Decl *d = m.typeDecls.lookup(c->name);
    ArrayRef<intel::Field> fields;
    if (auto *r = dyn_cast_or_null<intel::RecordDecl>(d)) {
      fields = r->fields;
      if (r->parameters.size() != c->args.size())
        return fail("record type with a wrong number of arguments",
                    b.getI1Type());
      SmallVector<Value> args;
      for (const intel::Expr *arg : c->args)
        args.push_back(expr(arg));
      for (auto [param, arg] : llvm::zip(r->parameters, args))
        bind(param, arg, false, nullptr);
    } else if (auto *x = dyn_cast_or_null<intel::ExceptionDecl>(d)) {
      fields = x->fields;
    }
    for (const intel::Field &f : fields)
      components.push_back({f.name->name, f.type});
    // The shape follows the structure, which sorts the fields by name.
    llvm::stable_sort(components, [](const auto &x, const auto &y) {
      return x.first < y.first;
    });
  }
  Value nonEmpty = boolConst(true);
  for (auto [name, componentType] : components)
    nonEmpty = andi(nonEmpty, shapeOf(componentType, shape, ranges));
  return nonEmpty;
}

//===----------------------------------------------------------------------===//
// BodyImporter: expressions
//===----------------------------------------------------------------------===//

Value BodyImporter::literal(const intel::Value &v) {
  switch (v.kind) {
  case intel::Value::Kind::Bool:
    return boolConst(v.boolValue);
  case intel::Value::Kind::Enum:
    return label(v.label);
  case intel::Value::Kind::Int:
  case intel::Value::Kind::IntN:
    return bigInt(v.text);
  case intel::Value::Kind::Bits: {
    APInt bits = APInt(v.text.size() * 4 + 2, v.text, 10);
    unsigned w = static_cast<unsigned>(v.width);
    bits = w ? bits.zextOrTrunc(std::max(bits.getBitWidth(), w)).trunc(w)
             : APInt::getZeroWidth();
    return ap::BitsConstantOp::create(b, loc, ap::BitsAttr::get(ctx, bits));
  }
  case intel::Value::Kind::String:
    return ISA::StringConstantOp::create(b, loc, v.text);
  case intel::Value::Kind::Tuple: {
    SmallVector<Value> elements;
    for (const intel::Value &e : v.elements)
      elements.push_back(literal(e));
    return tuple(elements);
  }
  case intel::Value::Kind::Mask:
  case intel::Value::Kind::Slice:
    break;
  }
  return fail("unsupported literal");
}

/// Returns the constant of an enumeration label. The labels of Boolean are
/// the constants of i1.
Value BodyImporter::label(const intel::Ident *name) {
  const intel::EnumDecl *e = m.labelEnums.lookup(name);
  if (!e)
    return fail("unknown enumeration label " + name->name);
  if (e == m.boolean)
    return boolConst(name->name == "True");
  auto type = dyn_cast_or_null<ISA::EnumType>(m.convert(m.named(e->name)));
  if (!type)
    return fail("cannot convert enumeration " + e->name->name);
  return ISA::EnumConstantOp::create(b, loc, type,
                                     StringAttr::get(ctx, name->name));
}

Value BodyImporter::readVar(const intel::Ident *name) {
  Binding binding = vars.lookup(name);
  if (binding.value) {
    if (!binding.isMutable)
      return binding.value;
    return var::LoadOp::create(b, loc, binding.value);
  }
  auto global = m.globals.find(name);
  if (global != m.globals.end()) {
    var::GlobalOp op = global->second.op;
    Value ref =
        var::GlobalRefOp::create(b, loc, var::RefType::get(ctx, op.getType()),
                                 FlatSymbolRefAttr::get(op.getSymNameAttr()));
    return var::LoadOp::create(b, loc, ref);
  }
  if (m.labelEnums.count(name))
    return label(name);
  return fail("unknown identifier " + identName(name));
}

void BodyImporter::writeVar(const intel::Ident *name, Value value) {
  Binding binding = vars.lookup(name);
  if (binding.value) {
    if (!binding.isMutable) {
      fail("assignment to constant " + identName(name));
      return;
    }
    var::StoreOp::create(b, loc, value, binding.value);
    return;
  }
  auto global = m.globals.find(name);
  if (global == m.globals.end()) {
    fail("unknown identifier " + identName(name));
    return;
  }
  var::GlobalOp op = global->second.op;
  Value ref =
      var::GlobalRefOp::create(b, loc, var::RefType::get(ctx, op.getType()),
                               FlatSymbolRefAttr::get(op.getSymNameAttr()));
  var::StoreOp::create(b, loc, value, ref);
}

Value BodyImporter::expr(const intel::Expr *e) {
  if (!e)
    return fail("missing expression");
  switch (e->kind) {
  case intel::Expr::Kind::Lit:
    return literal(cast<intel::LitExpr>(e)->value);
  case intel::Expr::Kind::Var:
    return readVar(cast<intel::VarExpr>(e)->name);
  case intel::Expr::Kind::TApply: {
    auto *x = cast<intel::TApplyExpr>(e);
    std::optional<Value> result = call(x->name, x->typeArgs, x->args);
    if (!result)
      return fail("call to a procedure used as a value");
    return *result;
  }
  case intel::Expr::Kind::Slices: {
    auto *x = cast<intel::SlicesExpr>(e);
    return sliceValue(expr(x->base), x->slices);
  }
  case intel::Expr::Kind::Field: {
    auto *x = cast<intel::FieldExpr>(e);
    return fieldOf(expr(x->base), x->field);
  }
  case intel::Expr::Kind::Fields: {
    auto *x = cast<intel::FieldsExpr>(e);
    return concatFields(expr(x->base), x->fields);
  }
  case intel::Expr::Kind::If:
    return ifExpr(cast<intel::IfExpr>(e));
  case intel::Expr::Kind::Let: {
    auto *x = cast<intel::LetExpr>(e);
    Value value = expr(x->value);
    Scope scope(vars);
    bind(x->name, value, false, x->type);
    return expr(x->body);
  }
  case intel::Expr::Kind::Assert: {
    auto *x = cast<intel::AssertExpr>(e);
    LocGuard guard(*this, x->loc);
    check(expr(x->cond), ISA::ErrorCode::DAF, "assertion failed");
    return expr(x->value);
  }
  case intel::Expr::Kind::WithChanges:
    return withChanges(cast<intel::WithChangesExpr>(e));
  case intel::Expr::Kind::Record:
    return record(cast<intel::RecordExpr>(e));
  case intel::Expr::Kind::ArrayInit:
    return arrayInit(cast<intel::ArrayInitExpr>(e));
  case intel::Expr::Kind::In: {
    auto *x = cast<intel::InExpr>(e);
    return pattern(expr(x->operand), x->pattern);
  }
  case intel::Expr::Kind::Tuple: {
    SmallVector<Value> elements;
    for (const intel::Expr *element : cast<intel::TupleExpr>(e)->elements)
      elements.push_back(expr(element));
    return tuple(elements);
  }
  case intel::Expr::Kind::Unknown:
    return arbitrary(cast<intel::UnknownExpr>(e)->type);
  case intel::Expr::Kind::AsType:
    // iii does not check type assertions.
    return expr(cast<intel::AsTypeExpr>(e)->operand);
  case intel::Expr::Kind::Concat: {
    SmallVector<Value> parts;
    for (const intel::Expr *element : cast<intel::ConcatExpr>(e)->elements)
      parts.push_back(expr(element));
    if (parts.size() == 1)
      return parts.front();
    return ap::BitsConcatOp::create(b, loc, parts);
  }
  case intel::Expr::Kind::Array: {
    auto *x = cast<intel::ArrayExpr>(e);
    Value array = expr(x->base);
    return arrayGet(array, expr(x->index));
  }
  case intel::Expr::Kind::Binop:
  case intel::Expr::Kind::Unop:
  case intel::Expr::Kind::UApply:
    return fail("expression before type checking");
  case intel::Expr::Kind::Slice:
    return fail("unsupported slice value");
  }
  return fail("unknown expression");
}

Value BodyImporter::ifExpr(const intel::IfExpr *e) {
  Block *join = newBlock();
  BlockArgument result;
  auto joinWith = [&](Value value) {
    if (!result)
      result = join->addArgument(value.getType(), loc);
    else if (value.getType() != result.getType())
      value =
          fail("conditional branches have different types", result.getType());
    branch(join, value);
  };
  for (const intel::ElsIfExpr &branchInfo : e->branches) {
    Value cond = expr(branchInfo.cond);
    Block *thenBlock = newBlock();
    Block *next = newBlock();
    cf::CondBranchOp::create(b, loc, cond, thenBlock, next);
    b.setInsertionPointToEnd(thenBlock);
    joinWith(expr(branchInfo.value));
    b.setInsertionPointToEnd(next);
  }
  joinWith(expr(e->elseValue));
  continueAt(join);
  return result;
}

/// Imports a short-circuit conjunction or disjunction, which evaluates its
/// right operand only when needed.
Value BodyImporter::lazy(Primitive p, ArrayRef<intel::Expr *> args) {
  if (args.size() != 2)
    return fail("malformed short-circuit operator", b.getI1Type());
  Value lhs = expr(args[0]);
  Block *rhsBlock = newBlock();
  Block *join = newBlock();
  BlockArgument result = join->addArgument(b.getI1Type(), loc);
  if (p == Primitive::LazyAnd)
    cf::CondBranchOp::create(b, loc, lhs, rhsBlock, ValueRange{}, join,
                             ValueRange{boolConst(false)});
  else
    cf::CondBranchOp::create(b, loc, lhs, join, ValueRange{boolConst(true)},
                             rhsBlock, ValueRange{});
  b.setInsertionPointToEnd(rhsBlock);
  Value rhs = expr(args[1]);
  branch(join, rhs);
  continueAt(join);
  return result;
}

/// Returns whether two values of the same type are equal.
Value BodyImporter::equal(Value lhs, Value rhs) {
  Type type = lhs.getType();
  if (type != rhs.getType())
    return fail("comparison of values of different types", b.getI1Type());
  if (isa<ap::IntType>(type))
    return icmp(Predicate::eq, lhs, rhs);
  if (isa<ap::BitsType>(type))
    return ap::BitsCmpOp::create(b, loc, Predicate::eq, lhs, rhs);
  if (type.isInteger(1))
    return arith::CmpIOp::create(b, loc, arith::CmpIPredicate::eq, lhs, rhs);
  if (isa<ISA::EnumType>(type))
    return ISA::EnumEqOp::create(b, loc, lhs, rhs);
  if (isa<ISA::StringType>(type))
    return ISA::StringEqOp::create(b, loc, lhs, rhs);
  if (auto s = dyn_cast<hw::StructType>(type)) {
    Value result = boolConst(true);
    for (const hw::StructType::FieldInfo &field : s.getElements())
      result = andi(
          result, equal(hw::StructExtractOp::create(b, loc, lhs, field.name),
                        hw::StructExtractOp::create(b, loc, rhs, field.name)));
    return result;
  }
  return fail("comparison of unsupported values", b.getI1Type());
}

std::optional<Value> BodyImporter::call(const intel::Ident *name,
                                        ArrayRef<intel::Expr *> typeArgs,
                                        ArrayRef<intel::Expr *> args,
                                        Value extra, bool target) {
  auto it = m.functions.find(name);
  if (it == m.functions.end())
    return fail("call to unknown function " + identName(name));
  const Function &f = it->second;
  if (f.primitive == Primitive::LazyAnd || f.primitive == Primitive::LazyOr)
    return lazy(f.primitive, args);
  if ((f.primitive == Primitive::BitsInMask ||
       f.primitive == Primitive::BitsNotInMask) &&
      args.size() == 2) {
    auto *mask = dyn_cast<intel::LitExpr>(args[1]);
    if (!mask || mask->value.kind != intel::Value::Kind::Mask)
      return fail("mask that is not a literal", b.getI1Type());
    Value matches = inMask(expr(args[0]), mask->value);
    return f.primitive == Primitive::BitsInMask ? matches : noti(matches);
  }
  auto eval = [&](const intel::Expr *e) {
    return target ? targetExpr(e) : expr(e);
  };
  SmallVector<Value> typeValues, argValues;
  for (const intel::Expr *e : typeArgs)
    typeValues.push_back(eval(e));
  for (const intel::Expr *e : args)
    argValues.push_back(eval(e));
  if (extra)
    argValues.push_back(extra);
  if (failed)
    return fail("call with a failed argument");
  if (f.primitive != Primitive::None)
    return primitive(f.primitive, typeValues, argValues);

  func::FuncOp callee = f.op;
  if (!callee)
    return fail("call to " + identName(name) +
                ", whose signature cannot be converted");
  SmallVector<Value> operands(typeValues);
  operands.append(argValues);
  FunctionType type = callee.getFunctionType();
  if (!llvm::equal(type.getInputs(), ValueRange(operands).getTypes()))
    return fail("arguments do not match the signature of " + identName(name));

  // The type checker of iii marks assignments to setters as not throwing,
  // even when the setter throws, so every call inside a try may throw.
  ValueRange results;
  if (handler) {
    Block *normal = newBlock();
    auto invoke = ISA::InvokeOp::create(
        b, loc, type.getResults(), callee.getSymNameAttr(), operands,
        ValueRange{}, ValueRange{}, ArrayAttr(), ArrayAttr(), normal, handler);
    b.setInsertionPointToEnd(normal);
    results = invoke.getResults();
  } else {
    results = func::CallOp::create(b, loc, callee, operands).getResults();
  }
  if (results.empty())
    return std::nullopt;
  return assumeResult(results[0], f.type->returnType, f, typeValues);
}

/// Returns the result of a call with the widths of its bitvectors that the
/// declared result type gives as literals or type parameters of the callee,
/// which the specializer needs for the result of a cut. A tuple is rebuilt
/// from its elements with their widths.
Value BodyImporter::assumeResult(Value value, const intel::Type *declared,
                                 const Function &f,
                                 ArrayRef<Value> typeValues) {
  const intel::Type *t = m.resolve(declared);
  if (auto *bits = dyn_cast_or_null<intel::BitsType>(t)) {
    if (!isa<ap::BitsType>(value.getType()))
      return value;
    Value width;
    if (auto *var = dyn_cast_or_null<intel::VarExpr>(bits->width)) {
      for (auto [i, param] : llvm::enumerate(f.type->parameters))
        if (i < typeValues.size() && param.name->name == var->name->name)
          width = typeValues[i];
    } else if (auto *lit = dyn_cast_or_null<intel::LitExpr>(bits->width)) {
      APInt n;
      if (lit->value.kind == intel::Value::Kind::Int &&
          !lit->value.text.getAsInteger(10, n))
        width = intConst(n);
    }
    if (!width)
      return value;
    return ap::BitsAssumeWidthOp::create(b, loc, value, width).getResult();
  }
  auto *tuple = dyn_cast_or_null<intel::TupleType>(t);
  auto structType = dyn_cast<hw::StructType>(value.getType());
  if (!tuple || !structType ||
      structType.getElements().size() != tuple->elements.size())
    return value;
  SmallVector<Value> fields;
  bool changed = false;
  for (auto [field, element] :
       llvm::zip(structType.getElements(), tuple->elements)) {
    Value extracted =
        hw::StructExtractOp::create(b, loc, value, field.name).getResult();
    Value assumed = assumeResult(extracted, element, f, typeValues);
    changed |= assumed != extracted;
    fields.push_back(assumed);
  }
  if (!changed) {
    for (Value field : fields)
      field.getDefiningOp()->erase();
    return value;
  }
  return hw::StructCreateOp::create(b, loc, structType, fields).getResult();
}

/// Returns `fdiv(x, y)` rounded towards minus infinity for a nonzero y of
/// either sign.
Value BodyImporter::floorDiv(Value x, Value y) {
  Value positive = icmp(Predicate::gt, y, intConst(0));
  return ap::IntFDivOp::create(b, loc, select(positive, x, neg(x)),
                               select(positive, y, neg(y)));
}

/// Returns the quotient of x and a nonzero y rounded towards zero.
Value BodyImporter::truncDiv(Value x, Value y) {
  Value q = ap::IntFDivOp::create(b, loc, ap::IntAbsOp::create(b, loc, x),
                                  ap::IntAbsOp::create(b, loc, y));
  Value xNeg = icmp(Predicate::lt, x, intConst(0));
  Value yNeg = icmp(Predicate::lt, y, intConst(0));
  Value negative = arith::XOrIOp::create(b, loc, xNeg, yNeg);
  return select(negative, neg(q), q);
}

/// Returns whether the bits selected by a mask have the values of the mask.
Value BodyImporter::inMask(Value bits, const intel::Value &mask) {
  if (!isa<ap::BitsType>(bits.getType()))
    return fail("mask match of a value that is not a bitvector", b.getI1Type());
  unsigned w = static_cast<unsigned>(mask.width);
  auto bitsOf = [&](StringRef text) {
    APInt v(text.size() * 4 + 2, text, 10);
    return w ? v.zextOrTrunc(std::max(v.getBitWidth(), w)).trunc(w)
             : APInt::getZeroWidth();
  };
  Value care = ap::BitsConstantOp::create(
      b, loc, ap::BitsAttr::get(ctx, bitsOf(mask.second)));
  Value expected = ap::BitsConstantOp::create(
      b, loc, ap::BitsAttr::get(ctx, bitsOf(mask.text)));
  Value masked = ap::BitsAndOp::create(b, loc, bits, care);
  return ap::BitsCmpOp::create(b, loc, Predicate::eq, masked, expected);
}

/// Imports a call to a function of the standard library that iii implements
/// natively, with the preconditions under which iii computes a value.
std::optional<Value> BodyImporter::primitive(Primitive p,
                                             ArrayRef<Value> typeArgs,
                                             ArrayRef<Value> args) {
  auto is = [&](size_t n, auto pred) {
    return args.size() == n &&
           llvm::all_of(args, [&](Value v) { return pred(v.getType()); });
  };
  auto isInt = [](Type t) { return isa<ap::IntType>(t); };
  auto isBits = [](Type t) { return isa<ap::BitsType>(t); };
  auto isBool = [](Type t) { return t.isInteger(1); };
  auto zero = [&] { return intConst(0); };
  auto bits = [&](Value v, Value w) -> Value {
    return ap::IntExtractOp::create(b, loc, v, zero(), w);
  };
  auto nonNegative = [&](Value v, ISA::ErrorCode code, StringRef message) {
    check(icmp(Predicate::ge, v, zero()), code, message);
  };
  auto nonZero = [&](Value v) {
    check(icmp(Predicate::ne, v, zero()), ISA::ErrorCode::BO,
          "division by zero");
  };
  auto boolCmp = [&](arith::CmpIPredicate pred) -> Value {
    return arith::CmpIOp::create(b, loc, pred, args[0], args[1]);
  };
  auto intCmp = [&](Predicate pred) -> Value {
    return icmp(pred, args[0], args[1]);
  };
  switch (p) {
  case Primitive::BoolEq:
    if (is(2, isBool))
      return boolCmp(arith::CmpIPredicate::eq);
    break;
  case Primitive::BoolNe:
    if (is(2, isBool))
      return boolCmp(arith::CmpIPredicate::ne);
    break;
  case Primitive::BoolNot:
    if (is(1, isBool))
      return noti(args[0]);
    break;
  case Primitive::StrictAnd:
    if (is(2, isBool))
      return arith::AndIOp::create(b, loc, args[0], args[1]).getResult();
    break;
  case Primitive::StrictOr:
    if (is(2, isBool))
      return arith::OrIOp::create(b, loc, args[0], args[1]).getResult();
    break;
  case Primitive::EnumEq:
  case Primitive::EnumNe:
    if (args.size() == 2 && args[0].getType() == args[1].getType() &&
        (isBool(args[0].getType()) || isa<ISA::EnumType>(args[0].getType()))) {
      Value eq = equal(args[0], args[1]);
      return p == Primitive::EnumEq ? eq : noti(eq);
    }
    break;
  case Primitive::IntEq:
    if (is(2, isInt))
      return intCmp(Predicate::eq);
    break;
  case Primitive::IntNe:
    if (is(2, isInt))
      return intCmp(Predicate::ne);
    break;
  case Primitive::IntGt:
    if (is(2, isInt))
      return intCmp(Predicate::gt);
    break;
  case Primitive::IntGe:
    if (is(2, isInt))
      return intCmp(Predicate::ge);
    break;
  case Primitive::IntLe:
    if (is(2, isInt))
      return intCmp(Predicate::le);
    break;
  case Primitive::IntLt:
    if (is(2, isInt))
      return intCmp(Predicate::lt);
    break;
  case Primitive::IntIsPowerOfTwo:
    if (is(1, isInt)) {
      Value positive = icmp(Predicate::gt, args[0], zero());
      Value x = select(positive, args[0], intConst(1));
      Value log = ap::IntFloorLog2Op::create(b, loc, x);
      Value power = ap::IntShlOp::create(b, loc, intConst(1), log);
      return andi(positive, icmp(Predicate::eq, x, power));
    }
    break;
  case Primitive::IntAdd:
    if (is(2, isInt))
      return add(args[0], args[1]);
    break;
  case Primitive::IntNegate:
    if (is(1, isInt))
      return neg(args[0]);
    break;
  case Primitive::IntSubtract:
    if (is(2, isInt))
      return sub(args[0], args[1]);
    break;
  case Primitive::IntMultiply:
    if (is(2, isInt))
      return mul(args[0], args[1]);
    break;
  case Primitive::IntShiftLeft:
  case Primitive::IntShiftRight:
    if (is(2, isInt)) {
      nonNegative(args[1], ISA::ErrorCode::BO, "negative shift");
      if (p == Primitive::IntShiftLeft)
        return ap::IntShlOp::create(b, loc, args[0], args[1]).getResult();
      return ap::IntShrOp::create(b, loc, args[0], args[1]).getResult();
    }
    break;
  case Primitive::IntPositiveDivide:
  case Primitive::IntPositiveRemainder:
    if (is(2, isInt)) {
      Value valid = andi(icmp(Predicate::ge, args[0], zero()),
                         icmp(Predicate::gt, args[1], zero()));
      check(valid, ISA::ErrorCode::BO,
            "division of a negative value or by a "
            "non-positive value");
      if (p == Primitive::IntPositiveDivide)
        return ap::IntFDivOp::create(b, loc, args[0], args[1]).getResult();
      return ap::IntModOp::create(b, loc, args[0], args[1]).getResult();
    }
    break;
  case Primitive::IntTruncatedDivide:
  case Primitive::IntTruncatedRemainder:
    if (is(2, isInt)) {
      nonZero(args[1]);
      Value q = truncDiv(args[0], args[1]);
      if (p == Primitive::IntTruncatedDivide)
        return q;
      return sub(args[0], mul(args[1], q));
    }
    break;
  case Primitive::IntFloorDivide:
  case Primitive::IntFloorRemainder:
    if (is(2, isInt)) {
      nonZero(args[1]);
      Value q = floorDiv(args[0], args[1]);
      if (p == Primitive::IntFloorDivide)
        return q;
      return sub(args[0], mul(args[1], q));
    }
    break;
  case Primitive::IntCeilingDivide:
  case Primitive::IntCeilingRemainder:
    if (is(2, isInt)) {
      nonZero(args[1]);
      Value q = neg(floorDiv(neg(args[0]), args[1]));
      if (p == Primitive::IntCeilingDivide)
        return q;
      return sub(args[0], mul(args[1], q));
    }
    break;
  case Primitive::IntModPowerOfTwo:
    if (is(2, isInt)) {
      nonNegative(args[1], ISA::ErrorCode::BO, "negative shift");
      Value power = ap::IntShlOp::create(b, loc, intConst(1), args[1]);
      return ap::IntModOp::create(b, loc, args[0], power).getResult();
    }
    break;
  case Primitive::IntAlignDown:
    if (is(2, isInt)) {
      nonZero(args[1]);
      return mul(args[1], truncDiv(args[0], args[1]));
    }
    break;
  case Primitive::IntPower2:
    if (is(1, isInt)) {
      nonNegative(args[0], ISA::ErrorCode::BO, "negative shift");
      return ap::IntShlOp::create(b, loc, intConst(1), args[0]).getResult();
    }
    break;
  case Primitive::BitsFromInteger:
    if (is(2, isInt)) {
      nonNegative(args[1], ISA::ErrorCode::BI, "negative width");
      return bits(args[0], args[1]);
    }
    break;
  case Primitive::BitsEq:
  case Primitive::BitsNe:
    if (is(2, isBits))
      return ap::BitsCmpOp::create(
                 b, loc, p == Primitive::BitsEq ? Predicate::eq : Predicate::ne,
                 args[0], args[1])
          .getResult();
    break;
  case Primitive::BitsAdd:
    if (is(2, isBits))
      return ap::BitsAddOp::create(b, loc, args[0], args[1]).getResult();
    break;
  case Primitive::BitsSubtract:
    if (is(2, isBits))
      return ap::BitsSubOp::create(b, loc, args[0], args[1]).getResult();
    break;
  case Primitive::BitsMultiply:
    if (is(2, isBits)) {
      Value product = mul(ap::BitsToUIntOp::create(b, loc, args[0]),
                          ap::BitsToUIntOp::create(b, loc, args[1]));
      return bits(product, width(args[0]));
    }
    break;
  case Primitive::BitsAnd:
    if (is(2, isBits))
      return ap::BitsAndOp::create(b, loc, args[0], args[1]).getResult();
    break;
  case Primitive::BitsOr:
    if (is(2, isBits))
      return ap::BitsOrOp::create(b, loc, args[0], args[1]).getResult();
    break;
  case Primitive::BitsXor:
    if (is(2, isBits))
      return ap::BitsXorOp::create(b, loc, args[0], args[1]).getResult();
    break;
  case Primitive::BitsNot:
    if (is(1, isBits))
      return ap::BitsNotOp::create(b, loc, args[0]).getResult();
    break;
  case Primitive::BitsZero:
  case Primitive::BitsAllOnes:
    if (is(1, isInt)) {
      nonNegative(args[0], ISA::ErrorCode::BI, "negative width");
      return bits(intConst(p == Primitive::BitsZero ? 0 : -1), args[0]);
    }
    break;
  case Primitive::BitsShiftLeft:
  case Primitive::BitsShiftRightLogical:
  case Primitive::BitsShiftRightArithmetic:
    if (args.size() == 2 && isBits(args[0].getType()) &&
        isInt(args[1].getType())) {
      Value x = args[0], amount = args[1];
      if (p == Primitive::BitsShiftLeft ||
          p == Primitive::BitsShiftRightLogical) {
        nonNegative(amount, ISA::ErrorCode::BO, "negative shift");
        if (p == Primitive::BitsShiftLeft)
          return ap::BitsShlOp::create(b, loc, x, amount).getResult();
        return ap::BitsLShrOp::create(b, loc, x, amount).getResult();
      }
      // iii returns an empty bitvector or a shift by zero unchanged, and
      // otherwise fails on a negative amount, and on an amount beyond the
      // width when the sign bit is set.
      Value w = width(x);
      Value unchanged = ori(icmp(Predicate::eq, w, zero()),
                            icmp(Predicate::eq, amount, zero()));
      Value top = ap::BitsExtractOp::create(b, loc, x, sub(w, intConst(1)),
                                            intConst(1));
      Value positive = ap::BitsCmpOp::create(
          b, loc, Predicate::eq, top,
          ap::BitsConstantOp::create(b, loc,
                                     ap::BitsAttr::get(ctx, APInt(1, 0))));
      Value inRange = andi(icmp(Predicate::gt, amount, zero()),
                           ori(positive, icmp(Predicate::le, amount, w)));
      check(ori(unchanged, inRange), ISA::ErrorCode::BO,
            "invalid arithmetic shift");
      return select(unchanged, x, ap::BitsAShrOp::create(b, loc, x, amount));
    }
    break;
  case Primitive::BitsPower2:
    if (is(2, isInt)) {
      nonNegative(args[0], ISA::ErrorCode::BO, "negative shift");
      nonNegative(args[1], ISA::ErrorCode::BI, "negative width");
      return bits(ap::IntShlOp::create(b, loc, intConst(1), args[0]), args[1]);
    }
    break;
  case Primitive::BitsMkMask:
    if (is(2, isInt)) {
      Value valid = andi(icmp(Predicate::ge, args[0], zero()),
                         icmp(Predicate::le, args[0], args[1]));
      check(valid, ISA::ErrorCode::BI, "mask wider than its bitvector");
      Value power = ap::IntShlOp::create(b, loc, intConst(1), args[0]);
      return bits(sub(power, intConst(1)), args[1]);
    }
    break;
  case Primitive::BitsZeroExtend:
  case Primitive::BitsSignExtend:
    if (args.size() == 2 && isBits(args[0].getType()) &&
        isInt(args[1].getType())) {
      Value x = args[0], target = args[1];
      check(icmp(Predicate::ge, target, width(x)), ISA::ErrorCode::DAF,
            "extension to a smaller width");
      if (p == Primitive::BitsZeroExtend)
        return ap::BitsZExtOp::create(b, loc, x, target).getResult();
      check(icmp(Predicate::gt, width(x), zero()), ISA::ErrorCode::BI,
            "sign extension of an empty bitvector");
      return ap::BitsSExtOp::create(b, loc, x, target).getResult();
    }
    break;
  case Primitive::BitsRepeat:
    if (args.size() == 2 && isBits(args[0].getType()) &&
        isInt(args[1].getType())) {
      nonNegative(args[1], ISA::ErrorCode::BI, "negative count");
      return ap::BitsReplicateOp::create(b, loc, args[0],
                                         mul(width(args[0]), args[1]))
          .getResult();
    }
    break;
  case Primitive::BitsAppend:
    if (is(2, isBits))
      return ap::BitsConcatOp::create(b, loc, ValueRange{args[0], args[1]})
          .getResult();
    break;
  case Primitive::BitsSigned:
    if (is(1, isBits)) {
      // iii takes the signed value of an empty bitvector as zero.
      Value nonEmpty = icmp(Predicate::gt, width(args[0]), zero());
      return select(nonEmpty, ap::BitsToSIntOp::create(b, loc, args[0]),
                    zero());
    }
    break;
  case Primitive::BitsUnsigned:
    if (is(1, isBits))
      return ap::BitsToUIntOp::create(b, loc, args[0]).getResult();
    break;
  case Primitive::PrintIntegerDec:
  case Primitive::PrintString:
    // Both print exactly as isa.print does.
    if (args.size() == 1 && (p == Primitive::PrintIntegerDec
                                 ? isInt(args[0].getType())
                                 : isa<ISA::StringType>(args[0].getType()))) {
      ISA::PrintOp::create(b, loc, args, /*newline=*/false, /*debug=*/false);
      return std::nullopt;
    }
    break;
  case Primitive::Unreachable:
    // The specification marks the path as impossible, and iii ends the
    // execution as failed on it.
    if (args.empty()) {
      ISA::UnreachableOp::create(b, loc, "Unreachable", ISA::ErrorCode::UNR);
      ensureOpen();
      return std::nullopt;
    }
    break;
  case Primitive::BitsShiftLeftUnrestricted:
  case Primitive::BitsShiftRightLogicalUnrestricted:
    // The body shifts with the restricted shift, which fails on a negative
    // amount, below the width and returns zero at or past it.
    if (args.size() == 2 && isBits(args[0].getType()) &&
        isInt(args[1].getType())) {
      nonNegative(args[1], ISA::ErrorCode::BO, "negative shift");
      if (p == Primitive::BitsShiftLeftUnrestricted)
        return ap::BitsShlOp::create(b, loc, args[0], args[1]).getResult();
      return ap::BitsLShrOp::create(b, loc, args[0], args[1]).getResult();
    }
    break;
  case Primitive::BitsShiftRightArithmeticUnrestricted:
    // Below the width, the body shifts with the restricted shift, with its
    // checks, and at or past it returns copies of the sign bit, which it
    // reads with a slice that fails on an empty bitvector.
    if (args.size() == 2 && isBits(args[0].getType()) &&
        isInt(args[1].getType())) {
      Value x = args[0], amount = args[1];
      Value w = width(x);
      Value restricted = icmp(Predicate::lt, amount, w);
      Value unchanged = ori(icmp(Predicate::eq, w, zero()),
                            icmp(Predicate::eq, amount, zero()));
      Value top = ap::BitsExtractOp::create(b, loc, x, sub(w, intConst(1)),
                                            intConst(1));
      Value positive = ap::BitsCmpOp::create(
          b, loc, Predicate::eq, top,
          ap::BitsConstantOp::create(b, loc,
                                     ap::BitsAttr::get(ctx, APInt(1, 0))));
      Value inRange = andi(icmp(Predicate::gt, amount, zero()),
                           ori(positive, icmp(Predicate::le, amount, w)));
      Value notRestricted =
          arith::XOrIOp::create(b, loc, restricted, boolConst(true));
      check(ori(notRestricted, ori(unchanged, inRange)), ISA::ErrorCode::BO,
            "invalid arithmetic shift");
      check(ori(restricted, icmp(Predicate::gt, w, zero())), ISA::ErrorCode::BI,
            "slice out of range");
      return select(andi(restricted, unchanged), x,
                    ap::BitsAShrOp::create(b, loc, x, amount));
    }
    break;
  case Primitive::BitsRotateLeft:
  case Primitive::BitsRotateRight:
    // The body rotates by the remainder of the amount by the width, which
    // fails on a negative amount or an empty bitvector.
    if (args.size() == 2 && isBits(args[0].getType()) &&
        isInt(args[1].getType())) {
      Value x = args[0], amount = args[1];
      check(andi(icmp(Predicate::ge, amount, zero()),
                 icmp(Predicate::gt, width(x), zero())),
            ISA::ErrorCode::BO,
            "division of a negative value or by a non-positive value");
      if (p == Primitive::BitsRotateLeft)
        return ap::BitsRotlOp::create(b, loc, x, amount).getResult();
      return ap::BitsRotrOp::create(b, loc, x, amount).getResult();
    }
    break;
  case Primitive::BitsCountLeadingZeroBits:
    if (args.size() == 1 && isBits(args[0].getType()))
      return sub(sub(width(args[0]), intConst(1)),
                 ap::BitsHighestSetBitOp::create(b, loc, args[0]));
    break;
  case Primitive::BitsCountTrailingZeroBits:
    if (args.size() == 1 && isBits(args[0].getType()))
      return ap::BitsLowestSetBitOp::create(b, loc, args[0]).getResult();
    break;
  case Primitive::BitsCountSetBits:
    if (args.size() == 1 && isBits(args[0].getType()))
      return ap::BitsCountOnesOp::create(b, loc, args[0]).getResult();
    break;
  case Primitive::None:
  case Primitive::LazyAnd:
  case Primitive::LazyOr:
  case Primitive::BitsInMask:
  case Primitive::BitsNotInMask:
    break;
  }
  return fail("unsupported operands of a builtin function");
}

/// Evaluates a bound of a slice. The type checker of iii accepts bitvectors
/// as bounds, which its interpreter rejects, so the import fails on them.
Value BodyImporter::sliceBound(const intel::Expr *e) {
  Value v = targetExpr(e);
  if (!isa<ap::IntType>(v.getType()))
    return fail("slice bound that is not an integer");
  return v;
}

/// Returns the low bit and the width of a slice.
std::pair<Value, Value> BodyImporter::slice(const intel::Slice &s) {
  switch (s.kind) {
  case intel::Slice::Kind::Single:
    return {sliceBound(s.first), intConst(1)};
  case intel::Slice::Kind::HiLo: {
    Value high = sliceBound(s.first);
    Value low = sliceBound(s.second);
    return {low, add(sub(high, low), intConst(1))};
  }
  case intel::Slice::Kind::LoWd:
    return {sliceBound(s.first), sliceBound(s.second)};
  case intel::Slice::Kind::HiWd: {
    Value high = sliceBound(s.first);
    Value w = sliceBound(s.second);
    return {add(sub(high, w), intConst(1)), w};
  }
  case intel::Slice::Kind::Element: {
    Value w = sliceBound(s.second);
    Value index = sliceBound(s.first);
    return {mul(index, w), w};
  }
  }
  return {fail("unknown slice"), intConst(0)};
}

/// Evaluates an expression of an assignment target, reusing its value when
/// the target is read before it is written.
Value BodyImporter::targetExpr(const intel::Expr *e) {
  if (!inTarget)
    return expr(e);
  auto it = targetCache.find(e);
  if (it != targetCache.end())
    return it->second;
  // The expressions inside the target expression, such as the index of an
  // array element, are ordinary expressions.
  inTarget = false;
  Value value = expr(e);
  inTarget = true;
  targetCache[e] = value;
  return value;
}

/// Returns whether the slice of the given low bit and width lies in a
/// bitvector, as iii checks.
Value BodyImporter::sliceInside(Value bits, Value lo, Value w) {
  Value loValid = icmp(Predicate::ge, lo, intConst(0));
  Value widthValid = icmp(Predicate::ge, w, intConst(0));
  Value fits = icmp(Predicate::le, add(lo, w), width(bits));
  return andi(andi(loValid, widthValid), fits);
}

Value BodyImporter::extractBits(Value bits, Value lo, Value w) {
  check(sliceInside(bits, lo, w), ISA::ErrorCode::BI, "slice out of range");
  return ap::BitsExtractOp::create(b, loc, bits, lo, w);
}

Value BodyImporter::insertBits(Value bits, Value lo, Value value) {
  check(sliceInside(bits, lo, width(value)), ISA::ErrorCode::BI,
        "slice out of range");
  return ap::BitsInsertOp::create(b, loc, bits, lo, value);
}

Value BodyImporter::sliceValue(Value base, ArrayRef<intel::Slice> slices) {
  bool isInt = isa<ap::IntType>(base.getType());
  if (!isInt && !isa<ap::BitsType>(base.getType()))
    return fail("slice of a value that is not a bitvector or an integer",
                bitsType());
  // Each slice is checked before the bounds of the next are evaluated.
  SmallVector<Value> parts;
  for (const intel::Slice &s : slices) {
    auto [lo, w] = slice(s);
    if (isInt) {
      Value valid = andi(icmp(Predicate::ge, lo, intConst(0)),
                         icmp(Predicate::ge, w, intConst(0)));
      check(valid, ISA::ErrorCode::BI, "slice out of range");
      parts.push_back(ap::IntExtractOp::create(b, loc, base, lo, w));
    } else {
      parts.push_back(extractBits(base, lo, w));
    }
  }
  if (parts.size() == 1)
    return parts.front();
  return ap::BitsConcatOp::create(b, loc, parts);
}

/// Returns an index into an array as an integer, after checking that it lies
/// inside the array.
Value BodyImporter::arrayIndex(Value array, Value i) {
  if (isa<ISA::EnumType>(i.getType()))
    i = ISA::EnumIndexOp::create(b, loc, i);
  if (!isa<ap::IntType>(i.getType()))
    return fail("array index that is not an integer");
  Value length = ISA::ArrayLengthOp::create(b, loc, array);
  Value nonnegative = icmp(Predicate::ge, i, intConst(0));
  Value below = icmp(Predicate::lt, i, length);
  check(andi(nonnegative, below), ISA::ErrorCode::BI,
        "array index out of range");
  return i;
}

Value BodyImporter::arrayGet(Value array, Value i) {
  if (!isa<ISA::ArrayType>(array.getType()))
    return fail("index into a value that is not an array");
  return ISA::ArrayGetOp::create(b, loc, array, arrayIndex(array, i));
}

Value BodyImporter::fieldOf(Value record, const intel::Ident *field) {
  auto type = dyn_cast<hw::StructType>(record.getType());
  if (!type || !type.getFieldType(field->name))
    return fail("access to an unknown field " + field->name);
  return hw::StructExtractOp::create(b, loc, record, field->name);
}

Value BodyImporter::concatFields(Value record,
                                 ArrayRef<const intel::Ident *> fields) {
  SmallVector<Value> parts;
  for (const intel::Ident *field : fields)
    parts.push_back(fieldOf(record, field));
  if (parts.size() == 1)
    return parts.front();
  return ap::BitsConcatOp::create(b, loc, parts);
}

Value BodyImporter::pattern(Value subject, const intel::Pattern &p) {
  switch (p.kind) {
  case intel::Pattern::Kind::Wildcard:
    return boolConst(true);
  case intel::Pattern::Kind::Lit:
    if (p.value.kind == intel::Value::Kind::Mask)
      return inMask(subject, p.value);
    return equal(subject, literal(p.value));
  case intel::Pattern::Kind::Const:
    return equal(subject, readVar(p.name));
  case intel::Pattern::Kind::Single:
    return equal(subject, expr(p.first));
  case intel::Pattern::Kind::Range: {
    if (!isa<ap::IntType>(subject.getType()))
      return fail("range pattern of a value that is not an integer",
                  b.getI1Type());
    Value above = icmp(Predicate::ge, subject, expr(p.first));
    Value below = icmp(Predicate::le, subject, expr(p.second));
    return andi(above, below);
  }
  case intel::Pattern::Kind::Set:
    return shortCircuit(p.elements.size(), /*any=*/true, [&](size_t k) {
      return pattern(subject, p.elements[k]);
    });
  case intel::Pattern::Kind::Tuple: {
    auto type = dyn_cast<hw::StructType>(subject.getType());
    if (!type || type.getElements().size() != p.elements.size())
      return fail("tuple pattern of a value that is not a tuple",
                  b.getI1Type());
    return shortCircuit(p.elements.size(), /*any=*/false, [&](size_t k) {
      Value field = hw::StructExtractOp::create(b, loc, subject,
                                                StringAttr::get(ctx, Twine(k)));
      return pattern(field, p.elements[k]);
    });
  }
  }
  return fail("unknown pattern", b.getI1Type());
}

/// Evaluates conditions in order until one is true, for any, or false,
/// otherwise, and returns the result.
Value BodyImporter::shortCircuit(size_t n, bool any,
                                 function_ref<Value(size_t)> condition) {
  if (n == 0)
    return boolConst(!any);
  Block *join = newBlock();
  BlockArgument result = join->addArgument(b.getI1Type(), loc);
  for (size_t k = 0; k < n; ++k) {
    Value c = condition(k);
    if (k + 1 == n) {
      branch(join, c);
      break;
    }
    Block *next = newBlock();
    if (any)
      cf::CondBranchOp::create(b, loc, c, join, ValueRange{boolConst(true)},
                               next, ValueRange{});
    else
      cf::CondBranchOp::create(b, loc, c, next, ValueRange{}, join,
                               ValueRange{boolConst(false)});
    b.setInsertionPointToEnd(next);
  }
  continueAt(join);
  return result;
}

Value BodyImporter::record(const intel::RecordExpr *e) {
  auto type = dyn_cast_or_null<hw::StructType>(m.convert(m.named(e->name)));
  if (!type)
    return fail("cannot convert the type of a record");
  // Field values are evaluated in source order and then placed in the order
  // of the structure.
  llvm::StringMap<Value> values;
  for (const intel::FieldAssign &f : e->fields)
    values[f.field->name] = expr(f.value);
  SmallVector<Value> fields;
  for (const hw::StructType::FieldInfo &field : type.getElements()) {
    Value value = values.lookup(field.name.getValue());
    if (!value)
      return fail("record without a value for field " + field.name.getValue(),
                  type);
    fields.push_back(value);
  }
  return hw::StructCreateOp::create(b, loc, type, fields);
}

Value BodyImporter::tuple(ArrayRef<Value> elements) {
  SmallVector<std::pair<StringAttr, Type>> fields;
  for (auto [i, element] : llvm::enumerate(elements))
    fields.push_back({StringAttr::get(ctx, Twine(i)), element.getType()});
  return hw::StructCreateOp::create(b, loc, structType(ctx, fields), elements);
}

Value BodyImporter::withChanges(const intel::WithChangesExpr *e) {
  Value value = expr(e->base);
  for (const intel::ChangeAssign &c : e->changes) {
    Value replacement = expr(c.value);
    if (c.change.isField) {
      auto type = dyn_cast<hw::StructType>(value.getType());
      if (!type || !type.getFieldType(c.change.field->name))
        return fail("change of an unknown field " + c.change.field->name);
      value = hw::StructInjectOp::create(b, loc, value, c.change.field->name,
                                         replacement);
      continue;
    }
    if (!isa<ap::BitsType>(value.getType()))
      return fail("change of slices of a value that is not a bitvector");
    // iii gives the first of several changed slices the least significant
    // bits of the value, unlike a slice assignment, so only a single slice
    // is imported.
    if (c.change.slices.size() != 1)
      return fail("change of several slices");
    auto [lo, w] = slice(c.change.slices.front());
    value = insertBits(value, lo, extractBits(replacement, intConst(0), w));
  }
  return value;
}

Value BodyImporter::arrayInit(const intel::ArrayInitExpr *e) {
  Type element = m.convert(e->type);
  if (!element)
    return fail("cannot convert the element type of an array");
  SmallVector<Value> values;
  for (const intel::Expr *x : e->elements)
    values.push_back(expr(x));
  Value first =
      values.empty() ? ub::PoisonOp::create(b, loc, element) : values.front();
  Value array = ISA::ArrayFillOp::create(
      b, loc, ISA::ArrayType::get(ctx, element),
      intConst(static_cast<int64_t>(values.size())), first);
  for (auto [i, v] : llvm::enumerate(values))
    if (i > 0)
      array = ISA::ArraySetOp::create(b, loc, array,
                                      intConst(static_cast<int64_t>(i)), v);
  return array;
}

/// Returns the exception type of a thrown expression, which is a record of
/// an exception type or a variable holding one.
const intel::Ident *BodyImporter::exceptionOf(const intel::Expr *e) {
  if (auto *r = dyn_cast<intel::RecordExpr>(e))
    return r->name;
  if (auto *v = dyn_cast<intel::VarExpr>(e)) {
    Binding binding = vars.lookup(v->name);
    const intel::Type *type = binding.value ? binding.type : nullptr;
    if (!type) {
      auto global = m.globals.find(v->name);
      if (global != m.globals.end())
        type = global->second.type;
    }
    if (auto *c = dyn_cast_or_null<intel::ConstructorType>(type))
      return c->name;
  }
  return nullptr;
}

//===----------------------------------------------------------------------===//
// BodyImporter: statements
//===----------------------------------------------------------------------===//

void BodyImporter::stmts(ArrayRef<intel::Stmt *> ss) {
  for (const intel::Stmt *s : ss)
    stmt(s);
}

void BodyImporter::scopedStmts(ArrayRef<intel::Stmt *> ss) {
  Scope scope(vars);
  stmts(ss);
}

void BodyImporter::stmt(const intel::Stmt *s) {
  if (!s) {
    fail("missing statement");
    return;
  }
  ensureOpen();
  LocGuard guard(*this, s->loc);
  switch (s->kind) {
  case intel::Stmt::Kind::Block:
    scopedStmts(cast<intel::BlockStmt>(s)->stmts);
    return;
  case intel::Stmt::Kind::VarDecl: {
    auto *x = cast<intel::VarDeclStmt>(s);
    declare(x->item, expr(x->init), x->constant);
    return;
  }
  case intel::Stmt::Kind::VarDeclsNoInit: {
    auto *x = cast<intel::VarDeclsNoInitStmt>(s);
    Type type = m.convert(x->type);
    if (!type) {
      fail("cannot convert the type of a variable");
      return;
    }
    // A variable without an initial value holds an unspecified value until
    // it is assigned.
    for (const intel::Ident *name : x->names) {
      Value ref = var::LocalOp::create(b, loc, var::RefType::get(ctx, type));
      var::StoreOp::create(b, loc, arbitrary(x->type), ref);
      bind(name, ref, true, x->type);
    }
    return;
  }
  case intel::Stmt::Kind::Assign: {
    auto *x = cast<intel::AssignStmt>(s);
    Value value = expr(x->value);
    targetCache.clear();
    readCache.clear();
    inTarget = true;
    assign(x->target, value);
    inTarget = false;
    targetCache.clear();
    readCache.clear();
    return;
  }
  case intel::Stmt::Kind::Return: {
    auto *x = cast<intel::ReturnStmt>(s);
    if (numResults == 0) {
      auto *unit = dyn_cast<intel::TupleExpr>(x->value);
      if (!unit || !unit->elements.empty()) {
        fail("return of a value from a procedure");
        return;
      }
      func::ReturnOp::create(b, loc);
      return;
    }
    func::ReturnOp::create(b, loc, expr(x->value));
    return;
  }
  case intel::Stmt::Kind::Assert:
    check(expr(cast<intel::AssertStmt>(s)->cond), ISA::ErrorCode::DAF,
          "assertion failed");
    return;
  case intel::Stmt::Kind::Throw:
    throwStmt(cast<intel::ThrowStmt>(s));
    return;
  case intel::Stmt::Kind::TCall: {
    auto *x = cast<intel::TCallStmt>(s);
    call(x->name, x->typeArgs, x->args);
    return;
  }
  case intel::Stmt::Kind::If:
    ifStmt(cast<intel::IfStmt>(s));
    return;
  case intel::Stmt::Kind::Case:
    caseStmt(cast<intel::CaseStmt>(s));
    return;
  case intel::Stmt::Kind::For:
    forStmt(cast<intel::ForStmt>(s));
    return;
  case intel::Stmt::Kind::While:
    whileStmt(cast<intel::WhileStmt>(s));
    return;
  case intel::Stmt::Kind::Repeat:
    repeatStmt(cast<intel::RepeatStmt>(s));
    return;
  case intel::Stmt::Kind::Try:
    tryStmt(cast<intel::TryStmt>(s));
    return;
  case intel::Stmt::Kind::UCall:
    fail("statement before type checking");
    return;
  }
  fail("unknown statement");
}

/// Binds the variables of a declaration item to the parts of a value.
void BodyImporter::declare(const intel::DeclItem &item, Value value,
                           bool constant) {
  switch (item.kind) {
  case intel::DeclItem::Kind::Var: {
    if (constant) {
      bind(item.name, value, false, item.type);
      return;
    }
    Value ref =
        var::LocalOp::create(b, loc, var::RefType::get(ctx, value.getType()));
    var::StoreOp::create(b, loc, value, ref);
    bind(item.name, ref, true, item.type);
    return;
  }
  case intel::DeclItem::Kind::Tuple: {
    auto type = dyn_cast<hw::StructType>(value.getType());
    if (!type || type.getElements().size() != item.elements.size()) {
      fail("declaration of a tuple from a value that is not a tuple");
      return;
    }
    for (auto [i, element] : llvm::enumerate(item.elements))
      declare(element,
              hw::StructExtractOp::create(b, loc, value,
                                          StringAttr::get(ctx, Twine(i))),
              constant);
    return;
  }
  case intel::DeclItem::Kind::BitTuple:
    fail("unsupported bit tuple declaration");
    return;
  case intel::DeclItem::Kind::Wildcard:
    return;
  }
}

void BodyImporter::ifStmt(const intel::IfStmt *s) {
  Block *join = newBlock();
  for (const intel::ElsIfStmt &branchInfo : s->branches) {
    Value cond = expr(branchInfo.cond);
    Block *thenBlock = newBlock();
    Block *next = newBlock();
    cf::CondBranchOp::create(b, loc, cond, thenBlock, next);
    b.setInsertionPointToEnd(thenBlock);
    {
      LocGuard guard(*this, branchInfo.loc);
      scopedStmts(branchInfo.body);
    }
    branch(join);
    b.setInsertionPointToEnd(next);
  }
  {
    LocGuard guard(*this, s->elseBlock.loc);
    scopedStmts(s->elseBlock.stmts);
  }
  branch(join);
  continueAt(join);
}

void BodyImporter::caseStmt(const intel::CaseStmt *s) {
  Value subject = expr(s->subject);
  Block *join = newBlock();
  for (const intel::Alt &alt : s->alts) {
    LocGuard guard(*this, alt.loc);
    Block *body = newBlock();
    Block *next = newBlock();
    Block *matched = alt.guard ? newBlock() : body;
    // The patterns are tried in order until one matches, and the guard is
    // evaluated only after a match.
    for (auto [k, p] : llvm::enumerate(alt.patterns)) {
      Value matches = pattern(subject, p);
      Block *rest = k + 1 == alt.patterns.size() ? next : newBlock();
      cf::CondBranchOp::create(b, loc, matches, matched, rest);
      b.setInsertionPointToEnd(rest);
    }
    if (alt.patterns.empty())
      cf::BranchOp::create(b, loc, next);
    if (alt.guard) {
      b.setInsertionPointToEnd(matched);
      cf::CondBranchOp::create(b, loc, expr(alt.guard), body, next);
    }
    b.setInsertionPointToEnd(body);
    scopedStmts(alt.body);
    branch(join);
    b.setInsertionPointToEnd(next);
  }
  if (s->otherwise) {
    LocGuard guard(*this, s->otherwise->loc);
    scopedStmts(s->otherwise->stmts);
    branch(join);
  } else {
    ISA::UnreachableOp::create(b, loc, "unmatched case", ISA::ErrorCode::UNR);
  }
  continueAt(join);
}

void BodyImporter::forStmt(const intel::ForStmt *s) {
  Value start = expr(s->start);
  Value stop = expr(s->stop);
  Value index = var::LocalOp::create(b, loc, var::RefType::get(ctx, intType()));
  var::StoreOp::create(b, loc, start, index);
  Block *header = newBlock();
  Block *body = newBlock();
  Block *exit = newBlock();
  branch(header);
  b.setInsertionPointToEnd(header);
  Value i = var::LoadOp::create(b, loc, index);
  bool down = s->direction == intel::Direction::Down;
  Value inRange = icmp(down ? Predicate::ge : Predicate::le, i, stop);
  cf::CondBranchOp::create(b, loc, inRange, body, exit);
  b.setInsertionPointToEnd(body);
  {
    Scope scope(vars);
    bind(s->var, i, false, nullptr);
    stmts(s->body);
  }
  if (!terminated()) {
    var::StoreOp::create(b, loc, add(i, intConst(down ? -1 : 1)), index);
    branch(header);
  }
  continueAt(exit);
}

void BodyImporter::whileStmt(const intel::WhileStmt *s) {
  Block *header = newBlock();
  Block *body = newBlock();
  Block *exit = newBlock();
  branch(header);
  b.setInsertionPointToEnd(header);
  Value cond = expr(s->cond);
  cf::CondBranchOp::create(b, loc, cond, body, exit);
  b.setInsertionPointToEnd(body);
  scopedStmts(s->body);
  branch(header);
  continueAt(exit);
}

void BodyImporter::repeatStmt(const intel::RepeatStmt *s) {
  Block *body = newBlock();
  Block *exit = newBlock();
  branch(body);
  b.setInsertionPointToEnd(body);
  {
    Scope scope(vars);
    stmts(s->body);
    ensureOpen();
    Value cond = expr(s->cond);
    cf::CondBranchOp::create(b, loc, cond, exit, body);
  }
  continueAt(exit);
}

void BodyImporter::throwStmt(const intel::ThrowStmt *s) {
  const intel::Ident *name = exceptionOf(s->value);
  auto it = name ? m.exceptions.find(name) : m.exceptions.end();
  if (it == m.exceptions.end()) {
    fail("throw of an unknown exception type");
    return;
  }
  Value payload = expr(s->value);
  Value exception = ISA::ExceptionCreateOp::create(
      b, loc, FlatSymbolRefAttr::get(it->second.getSymNameAttr()), payload);
  if (handler)
    cf::BranchOp::create(b, loc, handler, exception);
  else
    ISA::ThrowOp::create(b, loc, exception);
}

void BodyImporter::tryStmt(const intel::TryStmt *s) {
  Block *outer = handler;
  Block *handlerBlock = newBlock();
  Value exception =
      handlerBlock->addArgument(ISA::ExceptionType::get(ctx), loc);
  Block *join = newBlock();
  handler = handlerBlock;
  scopedStmts(s->body);
  handler = outer;
  branch(join);

  continueAt(handlerBlock);
  for (const intel::Catcher &catcher : s->catchers) {
    LocGuard guard(*this, catcher.loc);
    auto it = m.exceptions.find(catcher.exceptionType);
    if (it == m.exceptions.end()) {
      fail("catch of an unknown exception type " + catcher.exceptionType->name);
      return;
    }
    auto symbol = FlatSymbolRefAttr::get(it->second.getSymNameAttr());
    Value matches = ISA::ExceptionIsOp::create(b, loc, exception, symbol);
    Block *body = newBlock();
    Block *next = newBlock();
    cf::CondBranchOp::create(b, loc, matches, body, next);
    b.setInsertionPointToEnd(body);
    {
      Scope scope(vars);
      Value payload = ISA::ExceptionPayloadOp::create(
          b, loc, it->second.getPayload(), exception, symbol);
      bind(catcher.name, payload, false, m.named(catcher.exceptionType));
      stmts(catcher.body);
    }
    branch(join);
    b.setInsertionPointToEnd(next);
  }
  if (s->otherwise) {
    LocGuard guard(*this, s->otherwise->loc);
    scopedStmts(s->otherwise->stmts);
    branch(join);
  } else if (handler) {
    cf::BranchOp::create(b, loc, handler, exception);
  } else {
    ISA::ThrowOp::create(b, loc, exception);
  }
  continueAt(join);
}

//===----------------------------------------------------------------------===//
// BodyImporter: assignments
//===----------------------------------------------------------------------===//

/// Reads the current value of a part of an assignment target once per
/// assignment, as iii reads each part before it writes the target back.
Value BodyImporter::readLExprOnce(const intel::LExpr *le) {
  auto it = readCache.find(le);
  if (it != readCache.end())
    return it->second;
  Value value = readLExpr(le);
  readCache[le] = value;
  return value;
}

Value BodyImporter::readLExpr(const intel::LExpr *le) {
  switch (le->kind) {
  case intel::LExpr::Kind::Var:
    return readVar(cast<intel::VarLExpr>(le)->name);
  case intel::LExpr::Kind::Field: {
    auto *x = cast<intel::FieldLExpr>(le);
    return fieldOf(readLExprOnce(x->base), x->field);
  }
  case intel::LExpr::Kind::Fields: {
    auto *x = cast<intel::FieldsLExpr>(le);
    return concatFields(readLExprOnce(x->base), x->fields);
  }
  case intel::LExpr::Kind::Slices: {
    auto *x = cast<intel::SlicesLExpr>(le);
    return sliceValue(readLExprOnce(x->base), x->slices);
  }
  case intel::LExpr::Kind::Array: {
    // iii evaluates the index of an element before it reads the array.
    auto *x = cast<intel::ArrayLExpr>(le);
    Value i = targetExpr(x->index);
    return arrayGet(readLExprOnce(x->base), i);
  }
  case intel::LExpr::Kind::ReadWrite: {
    auto *x = cast<intel::ReadWriteLExpr>(le);
    std::optional<Value> value =
        call(x->getter, x->typeArgs, x->args, Value(), /*target=*/true);
    if (!value)
      return fail("getter without a result");
    return *value;
  }
  default:
    return fail("cannot read an assignment target");
  }
}

void BodyImporter::assign(const intel::LExpr *le, Value value) {
  switch (le->kind) {
  case intel::LExpr::Kind::Wildcard:
    return;
  case intel::LExpr::Kind::Var:
    writeVar(cast<intel::VarLExpr>(le)->name, value);
    return;
  case intel::LExpr::Kind::Field: {
    auto *x = cast<intel::FieldLExpr>(le);
    Value old = readLExprOnce(x->base);
    auto type = dyn_cast<hw::StructType>(old.getType());
    if (!type || !type.getFieldType(x->field->name)) {
      fail("assignment to an unknown field " + x->field->name);
      return;
    }
    assign(x->base,
           hw::StructInjectOp::create(b, loc, old, x->field->name, value));
    return;
  }
  case intel::LExpr::Kind::Fields:
  case intel::LExpr::Kind::BitTuple:
    // These targets have no syntax in .isa files, and iii assigns several
    // fields in the opposite order of reading them.
    fail("unsupported assignment target");
    return;
  case intel::LExpr::Kind::Slices: {
    auto *x = cast<intel::SlicesLExpr>(le);
    Value old = readLExprOnce(x->base);
    if (!isa<ap::BitsType>(old.getType()) ||
        !isa<ap::BitsType>(value.getType())) {
      fail("slice assignment to a value that is not a bitvector");
      return;
    }
    // As in iii, the slices are evaluated from the last, which receives the
    // least significant bits of the value, after the base is read.
    Value offset = intConst(0);
    for (const intel::Slice &s : llvm::reverse(x->slices)) {
      auto [lo, w] = slice(s);
      old = insertBits(old, lo, extractBits(value, offset, w));
      offset = add(offset, w);
    }
    assign(x->base, old);
    return;
  }
  case intel::LExpr::Kind::Tuple: {
    auto *x = cast<intel::TupleLExpr>(le);
    auto type = dyn_cast<hw::StructType>(value.getType());
    if (!type || type.getElements().size() != x->elements.size()) {
      fail("assignment of a value that is not a tuple to a tuple");
      return;
    }
    for (auto [i, element] : llvm::enumerate(x->elements))
      if (element->kind != intel::LExpr::Kind::Wildcard)
        assign(element, hw::StructExtractOp::create(
                            b, loc, value, StringAttr::get(ctx, Twine(i))));
    return;
  }
  case intel::LExpr::Kind::Array: {
    auto *x = cast<intel::ArrayLExpr>(le);
    Value index = targetExpr(x->index);
    Value old = readLExprOnce(x->base);
    if (!isa<ISA::ArrayType>(old.getType())) {
      fail("assignment to an element of a value that is not an array");
      return;
    }
    Value i = arrayIndex(old, index);
    assign(x->base, ISA::ArraySetOp::create(b, loc, old, i, value));
    return;
  }
  case intel::LExpr::Kind::Write: {
    auto *x = cast<intel::WriteLExpr>(le);
    call(x->setter, x->typeArgs, x->args, value, /*target=*/true);
    return;
  }
  case intel::LExpr::Kind::ReadWrite: {
    auto *x = cast<intel::ReadWriteLExpr>(le);
    call(x->setter, x->typeArgs, x->args, value, /*target=*/true);
    return;
  }
  }
  fail("unknown assignment target");
}
