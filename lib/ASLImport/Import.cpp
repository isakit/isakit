//===- Import.cpp - Import of typed ASL ASTs into MLIR --------------------===//
//
// The module importer declares exception types, globals, and functions, and
// then imports each global initializer and function body with a body
// importer. Statements lower to cf blocks, mutable locals to var locals, and
// every dynamic error to an explicit isa.assert. Facts proved by the type
// checker are attached with refining operations where values enter a body.
//
// A construct that cannot be imported is reported once per body, and the body
// is dropped: a function becomes a declaration and a global yields poison.
//
//===----------------------------------------------------------------------===//

#include "isakit/ASL/Import.h"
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

using namespace mlir;
namespace asl = isakit::asl;
namespace ap = isakit::ap;
namespace hw = circt::hw;
namespace ISA = isakit::isa;
namespace var = isakit::var;
using ap::Predicate;
using llvm::APInt;

namespace {

class ModuleImporter;

/// The binding of a name in a body: an SSA value for a `let` or an argument,
/// or the reference of a var local.
struct Binding {
  Value value;
  bool isMutable = false;
};

/// Imports one body, the body of a function or the initializer of a global.
class BodyImporter {
public:
  BodyImporter(ModuleImporter &module, Region &region, mlir::Location loc);

  void bind(StringRef name, Value value, bool isMutable) {
    vars.insert(name, {value, isMutable});
  }

  Value expr(const asl::Expr *e);
  void stmt(const asl::Stmt *s);
  Value refine(Value value, const asl::Type *type);
  Value refineResult(Value value, const asl::Type *type);
  SmallVector<Value> intBounds(const asl::IntType *type);
  Value guarded(Value value, ArrayRef<Value> conditions, Value fallback);
  Value unchecked(SmallVector<Value> &conditions, function_ref<Value()> eval);
  Value arbitrary(const asl::Type *type);
  Value shapeOf(const asl::Type *type, SmallVectorImpl<Value> &shape,
                SmallVectorImpl<int64_t> &ranges);
  bool needsShape(const asl::Type *type);
  bool resolvable(const asl::Type *type, bool here);
  bool shapeResolvable(const asl::Type *type);
  Value atc(Value value, const asl::Type *type);
  void prepare(const asl::LExpr *le);
  Value fail(const Twine &message, Type type = {});
  bool terminated();

  ModuleImporter &m;
  MLIRContext *ctx;
  OpBuilder b;
  Region &region;
  mlir::Location loc;
  bool failed = false;

private:
  using Scope = llvm::ScopedHashTableScope<StringRef, Binding>;

  /// The iteration counter of a loop with a limit, and the limit.
  struct LoopLimit {
    Value counter;
    Value bound;
  };

  /// Sets the current location for the lifetime of a node being imported.
  class LocGuard {
  public:
    LocGuard(BodyImporter &body, const asl::Location &l);
    ~LocGuard() { body.loc = saved; }

  private:
    BodyImporter &body;
    mlir::Location saved;
  };

  llvm::ScopedHashTable<StringRef, Binding> vars;
  Scope topScope{vars};
  /// The block handling exceptions raised in the current try body.
  Block *handler = nullptr;
  /// The values of the index and slice expressions of the current assignment
  /// target, when they are evaluated before the assignment.
  DenseMap<const asl::Expr *, Value> indexCache;
  /// Whether the index and slice expressions being evaluated belong to the
  /// current assignment target and go into the cache.
  bool preparing = false;
  /// While a fact is evaluated, the preconditions of its operations, which
  /// guard the fact instead of raising dynamic errors.
  SmallVector<Value> *factConditions = nullptr;

  Type intType() { return ap::IntType::get(ctx); }
  Value intConst(const APInt &value);
  Value intConst(int64_t value) { return intConst(APInt(64, value, true)); }
  Value boolConst(bool value);
  Value icmp(Predicate predicate, Value lhs, Value rhs);
  Value andi(Value lhs, Value rhs);
  Value ori(Value lhs, Value rhs);
  Value noti(Value value);
  Value all(ArrayRef<Value> conditions);
  Value add(Value lhs, Value rhs);
  void check(Value condition, ISA::ErrorCode code, StringRef message);

  Block *newBlock();
  void ensureOpen();
  void branch(Block *dest, ValueRange args = {});
  void continueAt(Block *block);

  bool resolvable(const asl::Expr *e, bool here = false);
  Value literal(const asl::Literal &literal, const asl::Expr *e);
  Value readVar(StringRef name, const asl::Expr *e);
  void writeVar(StringRef name, Value value);
  Value binop(const asl::BinopExpr *e);
  Value binop(asl::Binop op, Value lhs, Value rhs);
  Value shortCircuit(const asl::BinopExpr *e);
  Value unop(const asl::UnopExpr *e);
  Value membership(Value value, ArrayRef<Value> bounds);
  Value fill(Value length, Value value);
  std::optional<Value> call(const asl::Call &call, const asl::Expr *e);
  Value primitive(StringRef name, ArrayRef<Value> args);
  std::optional<Value> lowMask(const asl::Call &call, ArrayRef<Value> params);
  std::optional<Value> builtin(StringRef name, ArrayRef<Value> params,
                               ArrayRef<Value> args);
  std::pair<Value, Value> slice(const asl::Slice &s);
  Value index(const asl::Expr *e);
  Value sliceValue(Value base, ArrayRef<asl::Slice> slices);
  void checkSlice(Value bits, Value lo, Value width);
  Value sliceInside(Value bits, Value lo, Value width);
  Value extractBits(Value bits, Value lo, Value width);
  Value insertBits(Value bits, Value lo, Value value);
  Value arrayGet(Value array, Value index);
  Value fieldOf(Value record, StringRef field);
  Value concatFields(Value record, ArrayRef<StringRef> fields);
  Value collection(StringRef name);
  Value pattern(Value subject, const asl::Pattern &p);
  Value toString(Value value);
  Value condExpr(const asl::CondExpr *e);
  Value record(const asl::RecordExpr *e);
  Value tuple(ArrayRef<Value> elements);
  Value arrayLength(const asl::Expr *length);

  void decl(const asl::DeclStmt *s);
  void condStmt(const asl::CondStmt *s);
  void forStmt(const asl::ForStmt *s);
  void whileStmt(const asl::WhileStmt *s);
  void repeatStmt(const asl::RepeatStmt *s);
  void throwStmt(const asl::ThrowStmt *s);
  void tryStmt(const asl::TryStmt *s);
  void scopedStmt(const asl::Stmt *s);
  LoopLimit loopLimit(const asl::Expr *limit);
  void countIteration(const LoopLimit &limit);

  void assign(const asl::LExpr *le, Value value);
  Value readLExpr(const asl::LExpr *le);
};

class ModuleImporter {
public:
  ModuleImporter(const asl::Program &program, MLIRContext &context,
                 const asl::ImportOptions &options)
      : program(program), context(&context), builder(&context),
        options(options) {}

  asl::ImportResult run();

  mlir::Location location(const asl::Location &l);
  std::pair<const asl::Type *, StringRef> resolve(const asl::Type *type);
  Type convert(const asl::Type *type);
  Type convertNamed(StringRef name);

  const asl::Program &program;
  MLIRContext *context;
  OpBuilder builder;
  ModuleOp module;
  llvm::StringMap<const asl::Type *> typeDecls;
  llvm::StringMap<StringRef> labelEnums;
  llvm::StringMap<const asl::GlobalStorageDecl *> globalDecls;
  llvm::StringMap<var::GlobalOp> globals;
  llvm::StringMap<const asl::FuncDecl *> funcDecls;
  llvm::StringMap<func::FuncOp> funcs;
  llvm::StringMap<ISA::ExceptionTypeOp> exceptions;
  unsigned failures = 0;

private:
  const asl::ImportOptions &options;
  llvm::StringSet<> symbols;

  const asl::FuncDecl *entryPoint = nullptr;

  StringAttr uniqueSymbol(StringRef name);
  bool isEntryPoint(const asl::FuncDecl *d);
  void declareTypes();
  void declareGlobal(const asl::GlobalStorageDecl *d);
  void declareFunction(const asl::FuncDecl *d);
  void importGlobal(const asl::GlobalStorageDecl *d, var::GlobalOp op);
  void importFunction(const asl::FuncDecl *d, func::FuncOp op);
  bool isRoot(StringRef symbol);
  void importArguments(const asl::FuncDecl *d, func::FuncOp op);
};

} // namespace

//===----------------------------------------------------------------------===//
// ModuleImporter
//===----------------------------------------------------------------------===//

mlir::Location ModuleImporter::location(const asl::Location &l) {
  if (!l.isKnown())
    return UnknownLoc::get(context);
  return FileLineColLoc::get(context, program.getFiles()[l.file], l.startLine,
                             l.startCol + 1);
}

StringAttr ModuleImporter::uniqueSymbol(StringRef name) {
  std::string candidate = name.str();
  for (unsigned i = 1; !symbols.insert(candidate).second; ++i)
    candidate = (name + "_" + Twine(i)).str();
  return StringAttr::get(context, candidate);
}

/// Returns whether a subprogram is the entry point of the reference
/// interpreter: an overload of main without arguments whose return type is
/// written as an unconstrained integer. The type checker names overloads by
/// appending a suffix that starts with a character identifiers cannot
/// contain.
bool ModuleImporter::isEntryPoint(const asl::FuncDecl *d) {
  if (d->name.split('-').first != "main" || !d->args.empty() ||
      !d->parameters.empty() ||
      d->subprogramType != asl::SubprogramType::Function || !d->body)
    return false;
  auto *result = dyn_cast_or_null<asl::IntType>(d->returnType);
  return result &&
         result->constraintKind == asl::IntType::ConstraintKind::Unconstrained;
}

std::pair<const asl::Type *, StringRef>
ModuleImporter::resolve(const asl::Type *type) {
  StringRef name;
  for (unsigned depth = 0; type && depth < 64; ++depth) {
    auto *named = dyn_cast<asl::NamedType>(type);
    if (!named)
      return {type, name};
    name = named->name;
    auto it = typeDecls.find(name);
    if (it == typeDecls.end())
      return {nullptr, name};
    type = it->second;
  }
  return {nullptr, name};
}

/// Returns the fields of a structure type with the given names and types, or
/// a null type if a field type cannot be converted.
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

Type ModuleImporter::convert(const asl::Type *type) {
  auto [t, name] = resolve(type);
  if (!t)
    return {};
  switch (t->kind) {
  case asl::Type::Kind::Int:
    return ap::IntType::get(context);
  case asl::Type::Kind::Bits:
    return ap::BitsType::get(context);
  case asl::Type::Kind::Real:
    return ap::RealType::get(context);
  case asl::Type::Kind::String:
    return ISA::StringType::get(context);
  case asl::Type::Kind::Bool:
    return IntegerType::get(context, 1);
  case asl::Type::Kind::Enum: {
    // An enumeration is named after the type declaring its labels, since the
    // type checker also refers to it without a name.
    auto *e = cast<asl::EnumType>(t);
    SmallVector<Attribute> labels;
    for (StringRef label : e->labels)
      labels.push_back(StringAttr::get(context, label));
    auto declared = labelEnums.find(e->labels.front());
    if (declared != labelEnums.end())
      name = declared->second;
    return ISA::EnumType::get(context, StringAttr::get(context, name),
                              ArrayAttr::get(context, labels));
  }
  case asl::Type::Kind::Tuple: {
    SmallVector<std::pair<StringAttr, Type>> fields;
    for (auto [i, element] : llvm::enumerate(cast<asl::TupleType>(t)->elements))
      fields.push_back({StringAttr::get(context, Twine(i)), convert(element)});
    return structType(context, fields);
  }
  case asl::Type::Kind::Array: {
    Type element = convert(cast<asl::ArrayType>(t)->element);
    return element ? ISA::ArrayType::get(context, element) : Type();
  }
  case asl::Type::Kind::Record:
  case asl::Type::Kind::Exception:
  case asl::Type::Kind::Collection: {
    // The type checker lists the fields of a record in declaration order or
    // sorted by name, so structures always sort them by name.
    SmallVector<std::pair<StringAttr, Type>> fields;
    for (const asl::Field &field : cast<asl::StructuredType>(t)->fields)
      fields.push_back(
          {StringAttr::get(context, field.name), convert(field.type)});
    llvm::sort(fields, [](const auto &a, const auto &b) {
      return a.first.getValue() < b.first.getValue();
    });
    return structType(context, fields);
  }
  case asl::Type::Kind::Named:
    break;
  }
  return {};
}

Type ModuleImporter::convertNamed(StringRef name) {
  asl::NamedType named;
  named.name = name;
  return convert(&named);
}

void ModuleImporter::declareTypes() {
  for (const asl::Decl *d : program.getDecls())
    if (auto *t = dyn_cast<asl::TypeDecl>(d)) {
      typeDecls[t->name] = t->declType;
      if (auto *e = dyn_cast<asl::EnumType>(t->declType))
        for (StringRef label : e->labels)
          labelEnums[label] = t->name;
    }
  // Each name of an exception type, including an alias of another, is its own
  // exception type, since catchers match exceptions by name.
  for (const asl::Decl *d : program.getDecls()) {
    auto *t = dyn_cast<asl::TypeDecl>(d);
    if (!t)
      continue;
    const asl::Type *resolved = resolve(t->declType).first;
    if (!resolved || resolved->kind != asl::Type::Kind::Exception)
      continue;
    mlir::Location loc = location(d->loc);
    auto payload = dyn_cast_or_null<hw::StructType>(convert(t->declType));
    if (!payload) {
      emitError(loc) << "cannot convert the payload of exception " << t->name;
      ++failures;
      continue;
    }
    exceptions[t->name] =
        ISA::ExceptionTypeOp::create(builder, loc, uniqueSymbol(t->name),
                                     StringAttr(), TypeAttr::get(payload));
  }
}

void ModuleImporter::declareGlobal(const asl::GlobalStorageDecl *d) {
  mlir::Location loc = location(d->loc);
  const asl::Type *declType =
      d->declType ? d->declType : (d->init ? d->init->type : nullptr);
  Type type = convert(declType);
  if (!type) {
    emitError(loc) << "cannot convert the type of global " << d->name;
    ++failures;
    return;
  }
  var::GlobalKind kind = var::GlobalKind::var;
  switch (d->keyword) {
  case asl::GlobalStorageDecl::Keyword::Constant:
    kind = var::GlobalKind::constant;
    break;
  case asl::GlobalStorageDecl::Keyword::Config:
    kind = var::GlobalKind::config;
    break;
  case asl::GlobalStorageDecl::Keyword::Let:
    kind = var::GlobalKind::let;
    break;
  case asl::GlobalStorageDecl::Keyword::Var:
    break;
  }
  auto op = var::GlobalOp::create(
      builder, loc, uniqueSymbol(d->name), StringAttr(),
      var::GlobalKindAttr::get(context, kind), TypeAttr::get(type));
  globals[d->name] = op;
  globalDecls[d->name] = d;
}

void ModuleImporter::declareFunction(const asl::FuncDecl *d) {
  mlir::Location loc = location(d->loc);
  SmallVector<Type> inputs(d->parameters.size(), ap::IntType::get(context));
  for (const asl::Parameter &arg : d->args)
    inputs.push_back(convert(arg.type));
  SmallVector<Type> results;
  if (d->returnType)
    results.push_back(convert(d->returnType));
  if (llvm::any_of(inputs, [](Type t) { return !t; }) ||
      llvm::any_of(results, [](Type t) { return !t; })) {
    emitError(loc) << "cannot convert the signature of " << d->name;
    ++failures;
    return;
  }
  StringAttr symbol = d == entryPoint ? StringAttr::get(context, "main")
                                      : uniqueSymbol(d->name);
  auto op = func::FuncOp::create(builder, loc, symbol.getValue(),
                                 FunctionType::get(context, inputs, results));
  for (unsigned i = 0; i < d->parameters.size(); ++i)
    op.setArgAttr(i, "isa.parameter", UnitAttr::get(context));
  // The names of the arguments, without the prefix that aslref gives the
  // locals of its standard library.
  for (auto [i, arg] : llvm::enumerate(
           llvm::concat<const asl::Parameter>(d->parameters, d->args))) {
    StringRef name = arg.name;
    name.consume_front("__stdlib_local_");
    if (!name.empty())
      op.setArgAttr(i, "isa.name", StringAttr::get(context, name));
  }
  if (d->qualifier) {
    static const char *const names[] = {"pure", "readonly", "noreturn"};
    op->setAttr(
        "isa.qualifier",
        StringAttr::get(context, names[static_cast<unsigned>(*d->qualifier)]));
  }
  if (d->override)
    op->setAttr("isa.override",
                StringAttr::get(context, *d->override == asl::Override::Impdef
                                             ? "impdef"
                                             : "implementation"));
  if (d->builtin)
    op->setAttr("isa.builtin", UnitAttr::get(context));
  if (d->subprogramType == asl::SubprogramType::Setter)
    op->setAttr("isa.setter", UnitAttr::get(context));
  if (auto *limit = dyn_cast_or_null<asl::LiteralExpr>(d->recurseLimit)) {
    APInt value(limit->value.text.size() * 4 + 2, limit->value.text, 10);
    op->setAttr("isa.recurse_limit", ap::IntAttr::get(context, value));
  } else if (auto *limit = dyn_cast_or_null<asl::VarExpr>(d->recurseLimit);
             limit && globals.count(limit->name)) {
    op->setAttr(
        "isa.recurse_limit",
        FlatSymbolRefAttr::get(globals.lookup(limit->name).getSymNameAttr()));
  } else if (d->recurseLimit) {
    emitWarning(loc) << "recursion limit of " << d->name
                     << " is neither a literal nor a global and is ignored";
  }
  if (!d->body)
    op.setPrivate();
  funcs[d->name] = op;
  funcDecls[d->name] = d;
}

void ModuleImporter::importGlobal(const asl::GlobalStorageDecl *d,
                                  var::GlobalOp op) {
  Region &region = op.getInitializer();
  region.push_back(new Block());
  BodyImporter body(*this, region, op.getLoc());
  body.b.setInsertionPointToEnd(&region.front());
  Type type = op.getType();
  Value value = d->init ? body.expr(d->init)
                        : body.fail("global without an initial value", type);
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
  Value poison = ub::PoisonOp::create(b, op.getLoc(), type);
  var::YieldOp::create(b, op.getLoc(), poison);
}

void ModuleImporter::importFunction(const asl::FuncDecl *d, func::FuncOp op) {
  Block *entry = op.addEntryBlock();
  BodyImporter body(*this, op.getBody(), op.getLoc());
  body.b.setInsertionPointToEnd(entry);
  // Arguments are bound before they are refined, since the type of an
  // argument may refer to parameters and to other arguments.
  unsigned numParameters = d->parameters.size();
  for (auto [i, param] : llvm::enumerate(d->parameters))
    body.bind(param.name, entry->getArgument(i), false);
  for (auto [i, param] : llvm::enumerate(d->parameters))
    if (param.type)
      body.bind(param.name, body.refine(entry->getArgument(i), param.type),
                false);
  for (auto [i, arg] : llvm::enumerate(d->args))
    body.bind(arg.name, entry->getArgument(numParameters + i), false);
  for (auto [i, arg] : llvm::enumerate(d->args))
    body.bind(arg.name,
              body.refine(entry->getArgument(numParameters + i), arg.type),
              false);
  body.stmt(d->body);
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
/// type checker names with a suffix after a hyphen.
bool ModuleImporter::isRoot(StringRef symbol) {
  return llvm::any_of(options.roots, [&](StringRef root) {
    StringRef rest = symbol;
    return rest.consume_front(root) && (rest.empty() || rest.front() == '-');
  });
}

/// Gives a function that takes arguments a function that returns an
/// unspecified value of each of them with the shape its type gives it, which
/// the root names in isa.arguments. The shapes depend on the parameters, so
/// it takes the parameters and returns them first. A function with a type
/// that refers to another argument or calls a function, also in a field, gets
/// none.
void ModuleImporter::importArguments(const asl::FuncDecl *d, func::FuncOp op) {
  if (op.getNumArguments() == 0)
    return;
  unsigned n = d->parameters.size();
  ArrayRef<Type> types = op.getArgumentTypes();
  auto shapes = func::FuncOp::create(
      builder, op.getLoc(),
      uniqueSymbol((op.getSymName() + ".arguments").str()),
      FunctionType::get(context, types.take_front(n), types));
  shapes.setPrivate();
  Block *entry = shapes.addEntryBlock();
  BodyImporter body(*this, shapes.getBody(), op.getLoc());
  body.b.setInsertionPointToEnd(entry);
  SmallVector<Value> values;
  for (auto [i, param] : llvm::enumerate(d->parameters)) {
    Value value = entry->getArgument(i);
    body.bind(param.name, value, false);
    if (param.type)
      value = body.atc(value, param.type);
    body.bind(param.name, value, false);
    values.push_back(value);
  }
  for (const asl::Parameter &arg : d->args) {
    if (!body.shapeResolvable(arg.type)) {
      shapes.erase();
      return;
    }
    values.push_back(body.arbitrary(arg.type));
  }
  if (body.failed) {
    ++failures;
    shapes.erase();
    return;
  }
  func::ReturnOp::create(body.b, body.loc, values);
  op->setAttr("isa.arguments", FlatSymbolRefAttr::get(shapes.getSymNameAttr()));
}

asl::ImportResult ModuleImporter::run() {
  module = ModuleOp::create(UnknownLoc::get(context));
  ISA::setStage(module, ISA::Stage::Dynamic);
  builder.setInsertionPointToEnd(module.getBody());
  declareTypes();
  // Only the overload of main that the reference interpreter runs is named
  // main, although the type checker may have given it another name.
  symbols.insert("main");
  for (const asl::Decl *d : program.getDecls())
    if (auto *f = dyn_cast<asl::FuncDecl>(d); f && isEntryPoint(f))
      entryPoint = f;
  for (const asl::Decl *d : program.getDecls())
    if (auto *g = dyn_cast<asl::GlobalStorageDecl>(d))
      declareGlobal(g);
  // Functions appear in source order. Globals keep the order of the type
  // checker, which is the order their initializers run in.
  SmallVector<const asl::FuncDecl *> functions;
  for (const asl::Decl *d : program.getDecls())
    if (auto *f = dyn_cast<asl::FuncDecl>(d))
      functions.push_back(f);
  llvm::stable_sort(
      functions, [](const asl::FuncDecl *x, const asl::FuncDecl *y) {
        auto key = [](const asl::Location &l) {
          return std::make_tuple(l.isKnown(), l.file, l.startLine, l.startCol);
        };
        return key(x->loc) < key(y->loc);
      });
  for (const asl::FuncDecl *f : functions)
    declareFunction(f);
  for (const asl::Decl *d : program.getDecls()) {
    if (auto *g = dyn_cast<asl::GlobalStorageDecl>(d)) {
      auto it = globals.find(g->name);
      if (it != globals.end())
        importGlobal(g, it->second);
    }
  }
  for (const asl::FuncDecl *f : functions) {
    if (!f->body)
      continue;
    auto it = funcs.find(f->name);
    if (it != funcs.end())
      importFunction(f, it->second);
  }
  for (const asl::FuncDecl *f : functions)
    if (func::FuncOp op = funcs.lookup(f->name); op && isRoot(op.getSymName()))
      importArguments(f, op);
  asl::ImportResult result;
  result.module = module;
  result.failures = failures;
  return result;
}

asl::ImportResult asl::importProgram(const Program &program,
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

BodyImporter::LocGuard::LocGuard(BodyImporter &body, const asl::Location &l)
    : body(body), saved(body.loc) {
  if (l.isKnown())
    body.loc = body.m.location(l);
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

void BodyImporter::check(Value condition, ISA::ErrorCode code,
                         StringRef message) {
  if (factConditions)
    factConditions->push_back(condition);
  else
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

/// Returns whether a type expression can be evaluated in the current body
/// with the value it had where the type checker computed it. Unless the type
/// is evaluated here, every name must refer to an immutable value, since a
/// bound such as that of a for loop index may otherwise read state that
/// changed since. Calls are excluded, since evaluating one may raise an error
/// the program never raises.
bool BodyImporter::resolvable(const asl::Expr *e, bool here) {
  if (!e)
    return false;
  switch (e->kind) {
  case asl::Expr::Kind::Literal:
    return true;
  case asl::Expr::Kind::Var: {
    StringRef name = cast<asl::VarExpr>(e)->name;
    Binding binding = vars.lookup(name);
    if (binding.value)
      return here || !binding.isMutable;
    auto global = m.globals.find(name);
    if (global != m.globals.end())
      return here || global->second.getKind() != var::GlobalKind::var;
    return m.labelEnums.count(name);
  }
  case asl::Expr::Kind::Binop: {
    auto *x = cast<asl::BinopExpr>(e);
    return resolvable(x->lhs, here) && resolvable(x->rhs, here);
  }
  case asl::Expr::Kind::Unop:
    return resolvable(cast<asl::UnopExpr>(e)->operand, here);
  case asl::Expr::Kind::ATC: {
    auto *x = cast<asl::ATCExpr>(e);
    return resolvable(x->operand, here) && resolvable(x->target, here);
  }
  case asl::Expr::Kind::Cond: {
    auto *x = cast<asl::CondExpr>(e);
    return resolvable(x->cond, here) && resolvable(x->thenExpr, here) &&
           resolvable(x->elseExpr, here);
  }
  default:
    return false;
  }
}

/// Returns whether the expressions a type assertion evaluates in a type are
/// resolvable.
bool BodyImporter::resolvable(const asl::Type *type, bool here) {
  auto [t, name] = m.resolve(type);
  if (!t)
    return false;
  if (auto *i = dyn_cast<asl::IntType>(t))
    return i->constraintKind != asl::IntType::ConstraintKind::WellConstrained ||
           llvm::all_of(i->constraints, [&](const asl::IntConstraint &c) {
             return resolvable(c.low, here) &&
                    (!c.isRange || resolvable(c.high, here));
           });
  if (auto *bits = dyn_cast<asl::BitsType>(t))
    return resolvable(bits->width, here);
  if (auto *tuple = dyn_cast<asl::TupleType>(t))
    return llvm::all_of(tuple->elements, [&](const asl::Type *element) {
      return resolvable(element, here);
    });
  return true;
}

/// Returns whether every expression in the shape of a type is resolvable
/// here, also in the fields and elements of the type.
bool BodyImporter::shapeResolvable(const asl::Type *type) {
  auto [t, name] = m.resolve(type);
  if (!t)
    return false;
  if (auto *array = dyn_cast<asl::ArrayType>(t))
    return resolvable(array->length, /*here=*/true) &&
           shapeResolvable(array->element);
  if (auto *tuple = dyn_cast<asl::TupleType>(t))
    return llvm::all_of(tuple->elements, [&](const asl::Type *element) {
      return shapeResolvable(element);
    });
  if (auto *record = dyn_cast<asl::StructuredType>(t))
    return llvm::all_of(record->fields, [&](const asl::Field &f) {
      return shapeResolvable(f.type);
    });
  return resolvable(t, /*here=*/true);
}

//===----------------------------------------------------------------------===//
// BodyImporter: types, facts, and base values
//===----------------------------------------------------------------------===//

/// Returns whether every bound of a constrained integer type can be
/// evaluated.
static bool constraintsResolvable(const asl::IntType *type,
                                  function_ref<bool(const asl::Expr *)> ok) {
  for (const asl::IntConstraint &c : type->constraints)
    if (!ok(c.low) || (c.isRange && !ok(c.high)))
      return false;
  return true;
}

/// Evaluates the bounds of a constrained integer type as pairs of low and
/// high values, where an exact constraint has equal bounds.
SmallVector<Value> BodyImporter::intBounds(const asl::IntType *type) {
  SmallVector<Value> bounds;
  for (const asl::IntConstraint &c : type->constraints) {
    Value low = expr(c.low);
    bounds.push_back(low);
    bounds.push_back(c.isRange ? expr(c.high) : low);
  }
  return bounds;
}

/// Returns a value with no conditions on it, or the selection between the
/// value and a fallback that makes a fact trivial when the conditions fail.
Value BodyImporter::guarded(Value value, ArrayRef<Value> conditions,
                            Value fallback) {
  if (conditions.empty())
    return value;
  return arith::SelectOp::create(b, loc, all(conditions), value, fallback);
}

/// Evaluates part of a type without dynamic errors, adding the preconditions
/// of its operations to a list.
Value BodyImporter::unchecked(SmallVector<Value> &conditions,
                              function_ref<Value()> eval) {
  SmallVector<Value> *saved = factConditions;
  factConditions = &conditions;
  Value result = eval();
  factConditions = saved;
  return result;
}

Value BodyImporter::refine(Value value, const asl::Type *type) {
  auto [t, name] = m.resolve(type);
  if (!t || failed)
    return value;
  auto ok = [&](const asl::Expr *e) { return resolvable(e); };
  // A fact is evaluated without dynamic errors. When an operation in it has
  // its precondition violated, the fact falls back to one that always holds.
  SmallVector<Value> conditions;
  SmallVector<Value> *saved = factConditions;
  factConditions = &conditions;
  llvm::scope_exit restore([&] { factConditions = saved; });
  if (auto *i = dyn_cast<asl::IntType>(t)) {
    if (i->constraintKind != asl::IntType::ConstraintKind::WellConstrained ||
        !isa<ap::IntType>(value.getType()) || !constraintsResolvable(i, ok))
      return value;
    SmallVector<Value> bounds = intBounds(i);
    for (Value &bound : bounds)
      bound = guarded(bound, conditions, value);
    return ap::IntAssumeOp::create(b, loc, value, bounds);
  }
  if (auto *bits = dyn_cast<asl::BitsType>(t)) {
    if (!isa<ap::BitsType>(value.getType()) || !ok(bits->width))
      return value;
    Value width = expr(bits->width);
    if (!conditions.empty())
      width =
          guarded(width, conditions, ap::BitsWidthOp::create(b, loc, value));
    return ap::BitsAssumeWidthOp::create(b, loc, value, width);
  }
  if (auto *array = dyn_cast<asl::ArrayType>(t)) {
    if (!isa<ISA::ArrayType>(value.getType()) || !ok(array->length))
      return value;
    Value length = expr(array->length);
    if (!conditions.empty())
      length = guarded(length, conditions,
                       ISA::ArrayLengthOp::create(b, loc, value));
    return ISA::ArrayAssumeLengthOp::create(b, loc, value, length);
  }
  return value;
}

/// Returns the result of a call with the facts of its type, which the
/// specializer needs for the result of a cut. A tuple is rebuilt from its
/// elements with their facts. An array gets no fact, since aslref leaves the
/// parameters of the callee in the length of the type of the call.
Value BodyImporter::refineResult(Value value, const asl::Type *type) {
  const asl::Type *t = m.resolve(type).first;
  if (isa_and_nonnull<asl::ArrayType>(t))
    return value;
  auto *tuple = dyn_cast_or_null<asl::TupleType>(t);
  if (!tuple || failed)
    return refine(value, type);
  SmallVector<Value> elements;
  bool changed = false;
  for (auto [i, element] : llvm::enumerate(tuple->elements)) {
    Value extracted = fieldOf(value, std::to_string(i));
    elements.push_back(refineResult(extracted, element));
    changed |= elements.back() != extracted;
  }
  if (changed)
    return this->tuple(elements);
  for (Value element : elements)
    element.getDefiningOp()->erase();
  return value;
}

/// Evaluates the length of an array, which is the number of labels when it
/// names an enumeration.
Value BodyImporter::arrayLength(const asl::Expr *length) {
  if (auto *v = dyn_cast<asl::VarExpr>(length)) {
    auto it = m.typeDecls.find(v->name);
    if (it != m.typeDecls.end())
      if (auto *e = dyn_cast<asl::EnumType>(it->second))
        return intConst(e->labels.size());
  }
  return expr(length);
}

//===----------------------------------------------------------------------===//
// BodyImporter: expressions
//===----------------------------------------------------------------------===//

Value BodyImporter::literal(const asl::Literal &literal, const asl::Expr *e) {
  switch (literal.kind) {
  case asl::Literal::Kind::Int:
    return intConst(APInt(literal.text.size() * 4 + 2, literal.text, 10));
  case asl::Literal::Kind::Bool:
    return boolConst(literal.boolValue);
  case asl::Literal::Kind::Real: {
    auto [num, den] = literal.text.split('/');
    APInt n(num.size() * 4 + 2, num, 10);
    APInt d = den.empty() ? APInt(2, 1) : APInt(den.size() * 4 + 2, den, 10);
    return ap::RealConstantOp::create(b, loc, ap::RealAttr::get(ctx, n, d));
  }
  case asl::Literal::Kind::BitVector: {
    unsigned width = literal.text.size();
    APInt bits = width ? APInt(width, literal.text, 2) : APInt::getZeroWidth();
    return ap::BitsConstantOp::create(b, loc, ap::BitsAttr::get(ctx, bits));
  }
  case asl::Literal::Kind::String:
    return ISA::StringConstantOp::create(b, loc, literal.text);
  case asl::Literal::Kind::Label: {
    auto it = m.labelEnums.find(literal.text);
    Type type = it != m.labelEnums.end() ? m.convertNamed(it->second) : Type();
    auto enumType = dyn_cast_or_null<ISA::EnumType>(type);
    if (!enumType)
      return fail("unknown enumeration label " + literal.text);
    return ISA::EnumConstantOp::create(b, loc, enumType,
                                       StringAttr::get(ctx, literal.text));
  }
  }
  return fail("unknown literal");
}

Value BodyImporter::readVar(StringRef name, const asl::Expr *e) {
  Binding binding = vars.lookup(name);
  if (binding.value) {
    if (!binding.isMutable)
      return binding.value;
    Value value = var::LoadOp::create(b, loc, binding.value);
    return e ? refine(value, e->type) : value;
  }
  auto global = m.globals.find(name);
  if (global != m.globals.end()) {
    var::GlobalOp op = global->second;
    Value ref =
        var::GlobalRefOp::create(b, loc, var::RefType::get(ctx, op.getType()),
                                 FlatSymbolRefAttr::get(op.getSymNameAttr()));
    Value value = var::LoadOp::create(b, loc, ref);
    return e ? refine(value, e->type) : value;
  }
  if (m.labelEnums.count(name)) {
    asl::Literal label;
    label.kind = asl::Literal::Kind::Label;
    label.text = name;
    return literal(label, e);
  }
  return fail("unknown identifier " + name);
}

void BodyImporter::writeVar(StringRef name, Value value) {
  Binding binding = vars.lookup(name);
  if (binding.value) {
    if (!binding.isMutable) {
      fail("cannot assign to immutable " + name);
      return;
    }
    var::StoreOp::create(b, loc, value, binding.value);
    return;
  }
  auto global = m.globals.find(name);
  if (global == m.globals.end()) {
    fail("unknown identifier " + name);
    return;
  }
  var::GlobalOp op = global->second;
  Value ref =
      var::GlobalRefOp::create(b, loc, var::RefType::get(ctx, op.getType()),
                               FlatSymbolRefAttr::get(op.getSymNameAttr()));
  var::StoreOp::create(b, loc, value, ref);
}

Value BodyImporter::expr(const asl::Expr *e) {
  if (!e)
    return fail("missing expression");
  LocGuard guard(*this, e->loc);
  switch (e->kind) {
  case asl::Expr::Kind::Literal:
    return literal(cast<asl::LiteralExpr>(e)->value, e);
  case asl::Expr::Kind::Var:
    return readVar(cast<asl::VarExpr>(e)->name, e);
  case asl::Expr::Kind::ATC: {
    auto *x = cast<asl::ATCExpr>(e);
    return atc(expr(x->operand), x->target);
  }
  case asl::Expr::Kind::Binop:
    return binop(cast<asl::BinopExpr>(e));
  case asl::Expr::Kind::Unop:
    return unop(cast<asl::UnopExpr>(e));
  case asl::Expr::Kind::Call: {
    std::optional<Value> result = call(cast<asl::CallExpr>(e)->call, e);
    if (!result)
      return fail("call to a procedure used as a value");
    return *result;
  }
  case asl::Expr::Kind::Slice: {
    auto *x = cast<asl::SliceExpr>(e);
    return sliceValue(expr(x->base), x->slices);
  }
  case asl::Expr::Kind::Cond:
    return condExpr(cast<asl::CondExpr>(e));
  case asl::Expr::Kind::GetArray: {
    auto *x = cast<asl::GetArrayExpr>(e);
    Value array = expr(x->base);
    Value i = expr(x->index);
    return refine(arrayGet(array, i), e->type);
  }
  case asl::Expr::Kind::GetField: {
    auto *x = cast<asl::GetFieldExpr>(e);
    return refine(fieldOf(expr(x->base), x->field), e->type);
  }
  case asl::Expr::Kind::GetFields: {
    auto *x = cast<asl::GetFieldsExpr>(e);
    return concatFields(expr(x->base), x->fields);
  }
  case asl::Expr::Kind::GetCollectionFields: {
    auto *x = cast<asl::GetCollectionFieldsExpr>(e);
    return concatFields(collection(x->collection), x->fields);
  }
  case asl::Expr::Kind::GetItem: {
    auto *x = cast<asl::GetItemExpr>(e);
    return refine(fieldOf(expr(x->base), std::to_string(x->index)), e->type);
  }
  case asl::Expr::Kind::Record:
    return record(cast<asl::RecordExpr>(e));
  case asl::Expr::Kind::Tuple: {
    SmallVector<Value> elements;
    for (const asl::Expr *element : cast<asl::TupleExpr>(e)->elements)
      elements.push_back(expr(element));
    return tuple(elements);
  }
  case asl::Expr::Kind::Array: {
    auto *x = cast<asl::ArrayExpr>(e);
    Value length = arrayLength(x->length);
    return fill(length, expr(x->value));
  }
  case asl::Expr::Kind::Arbitrary:
    return arbitrary(cast<asl::ArbitraryExpr>(e)->valueType);
  case asl::Expr::Kind::Pattern: {
    auto *x = cast<asl::PatternExpr>(e);
    Value subject = expr(x->subject);
    Value result = boolConst(false);
    for (const asl::Pattern &p : x->patterns)
      result = ori(result, pattern(subject, p));
    return x->negative ? noti(result) : result;
  }
  }
  return fail("unknown expression");
}

Value BodyImporter::condExpr(const asl::CondExpr *e) {
  Value cond = expr(e->cond);
  // A fact has no calls and raises no errors, so both branches are evaluated
  // and the preconditions of each apply only when it is taken.
  if (factConditions) {
    SmallVector<Value> thenConditions, elseConditions;
    Value thenValue =
        unchecked(thenConditions, [&] { return expr(e->thenExpr); });
    Value elseValue =
        unchecked(elseConditions, [&] { return expr(e->elseExpr); });
    if (thenValue.getType() != elseValue.getType())
      return fail("conditional branches have different types",
                  thenValue.getType());
    if (!thenConditions.empty() || !elseConditions.empty()) {
      Value thenFact = all(thenConditions);
      Value elseFact = all(elseConditions);
      factConditions->push_back(
          arith::SelectOp::create(b, loc, cond, thenFact, elseFact));
    }
    return arith::SelectOp::create(b, loc, cond, thenValue, elseValue);
  }
  Block *thenBlock = newBlock();
  Block *elseBlock = newBlock();
  Block *join = newBlock();
  cf::CondBranchOp::create(b, loc, cond, thenBlock, elseBlock);
  b.setInsertionPointToEnd(thenBlock);
  Value thenValue = expr(e->thenExpr);
  BlockArgument result = join->addArgument(thenValue.getType(), loc);
  branch(join, thenValue);
  b.setInsertionPointToEnd(elseBlock);
  Value elseValue = expr(e->elseExpr);
  if (elseValue.getType() != result.getType())
    elseValue =
        fail("conditional branches have different types", result.getType());
  branch(join, elseValue);
  continueAt(join);
  return result;
}

Value BodyImporter::shortCircuit(const asl::BinopExpr *e) {
  Value lhs = expr(e->lhs);
  if (factConditions) {
    SmallVector<Value> conditions;
    Value rhs = unchecked(conditions, [&] { return expr(e->rhs); });
    // The right operand is evaluated when the left one is true, except for
    // a disjunction.
    Value skipped = e->op == asl::Binop::BOr ? lhs : noti(lhs);
    if (!conditions.empty())
      factConditions->push_back(ori(skipped, all(conditions)));
    if (e->op == asl::Binop::BAnd)
      return andi(lhs, rhs);
    return ori(skipped, rhs);
  }
  Block *rhsBlock = newBlock();
  Block *join = newBlock();
  BlockArgument result = join->addArgument(b.getI1Type(), loc);
  if (e->op == asl::Binop::BAnd)
    cf::CondBranchOp::create(b, loc, lhs, rhsBlock, ValueRange{}, join,
                             ValueRange{boolConst(false)});
  else if (e->op == asl::Binop::BOr)
    cf::CondBranchOp::create(b, loc, lhs, join, ValueRange{boolConst(true)},
                             rhsBlock, ValueRange{});
  else
    cf::CondBranchOp::create(b, loc, lhs, rhsBlock, ValueRange{}, join,
                             ValueRange{boolConst(true)});
  b.setInsertionPointToEnd(rhsBlock);
  Value rhs = expr(e->rhs);
  branch(join, rhs);
  continueAt(join);
  return result;
}

Value BodyImporter::binop(const asl::BinopExpr *e) {
  if (e->op == asl::Binop::BAnd || e->op == asl::Binop::BOr ||
      e->op == asl::Binop::Impl)
    return shortCircuit(e);
  Value lhs = expr(e->lhs);
  Value rhs = expr(e->rhs);
  return binop(e->op, lhs, rhs);
}

Value BodyImporter::binop(asl::Binop op, Value lhs, Value rhs) {
  using asl::Binop;
  Type lt = lhs.getType(), rt = rhs.getType();
  auto predicate = [&]() -> std::optional<Predicate> {
    switch (op) {
    case Binop::Eq:
      return Predicate::eq;
    case Binop::Ne:
      return Predicate::ne;
    case Binop::Lt:
      return Predicate::lt;
    case Binop::Le:
      return Predicate::le;
    case Binop::Gt:
      return Predicate::gt;
    case Binop::Ge:
      return Predicate::ge;
    default:
      return std::nullopt;
    }
  }();
  bool isEquality = op == Binop::Eq || op == Binop::Ne;

  if (op == Binop::StrConcat) {
    Value lhsString = toString(lhs);
    Value rhsString = toString(rhs);
    return ISA::StringConcatOp::create(b, loc, lhsString, rhsString);
  }

  if (isa<ap::IntType>(lt) && isa<ap::RealType>(rt) && op == Binop::Mul)
    return ap::RealMulOp::create(b, loc, ap::RealFromIntOp::create(b, loc, lhs),
                                 rhs);

  if (isa<ap::IntType>(lt) && isa<ap::IntType>(rt)) {
    auto zero = [&] { return intConst(0); };
    switch (op) {
    case Binop::Add:
      return add(lhs, rhs);
    case Binop::Sub:
      return ap::IntSubOp::create(b, loc, lhs, rhs);
    case Binop::Mul:
      return ap::IntMulOp::create(b, loc, lhs, rhs);
    case Binop::Div: {
      check(icmp(Predicate::gt, rhs, zero()), ISA::ErrorCode::BO,
            "division by a non-positive value");
      Value remainder = ap::IntModOp::create(b, loc, lhs, rhs);
      check(icmp(Predicate::eq, remainder, zero()), ISA::ErrorCode::BO,
            "inexact division");
      return ap::IntDivOp::create(b, loc, lhs, rhs);
    }
    case Binop::DivRM:
      check(icmp(Predicate::gt, rhs, zero()), ISA::ErrorCode::BO,
            "division by a non-positive value");
      return ap::IntFDivOp::create(b, loc, lhs, rhs);
    case Binop::Mod:
      check(icmp(Predicate::gt, rhs, zero()), ISA::ErrorCode::BO,
            "modulo by a non-positive value");
      return ap::IntModOp::create(b, loc, lhs, rhs);
    case Binop::Pow:
      check(icmp(Predicate::ge, rhs, zero()), ISA::ErrorCode::BO,
            "negative exponent");
      return ap::IntPowOp::create(b, loc, lhs, rhs);
    case Binop::Shl:
      check(icmp(Predicate::ge, rhs, zero()), ISA::ErrorCode::BO,
            "negative shift");
      return ap::IntShlOp::create(b, loc, lhs, rhs);
    case Binop::Shr:
      check(icmp(Predicate::ge, rhs, zero()), ISA::ErrorCode::BO,
            "negative shift");
      return ap::IntShrOp::create(b, loc, lhs, rhs);
    default:
      if (predicate)
        return icmp(*predicate, lhs, rhs);
      break;
    }
  }

  if (isa<ap::RealType>(lt) && (isa<ap::RealType>(rt) || op == Binop::Mul)) {
    if (isa<ap::IntType>(rt))
      rhs = ap::RealFromIntOp::create(b, loc, rhs);
    switch (op) {
    case Binop::Add:
      return ap::RealAddOp::create(b, loc, lhs, rhs);
    case Binop::Sub:
      return ap::RealSubOp::create(b, loc, lhs, rhs);
    case Binop::Mul:
      return ap::RealMulOp::create(b, loc, lhs, rhs);
    case Binop::RDiv: {
      Value zero = ap::RealConstantOp::create(
          b, loc, ap::RealAttr::get(ctx, APInt(2, 0), APInt(2, 1)));
      check(ap::RealCmpOp::create(b, loc, Predicate::ne, rhs, zero),
            ISA::ErrorCode::BO, "division by zero");
      return ap::RealDivOp::create(b, loc, lhs, rhs);
    }
    default:
      if (predicate)
        return ap::RealCmpOp::create(b, loc, *predicate, lhs, rhs);
      break;
    }
  }

  if (isa<ap::RealType>(lt) && isa<ap::IntType>(rt) && op == Binop::Pow) {
    Value zero = ap::RealConstantOp::create(
        b, loc, ap::RealAttr::get(ctx, APInt(2, 0), APInt(2, 1)));
    Value nonzero = ap::RealCmpOp::create(b, loc, Predicate::ne, lhs, zero);
    Value nonnegative = icmp(Predicate::ge, rhs, intConst(0));
    check(ori(nonzero, nonnegative), ISA::ErrorCode::BO,
          "zero raised to a negative power");
    return ap::RealPowOp::create(b, loc, lhs, rhs);
  }

  if (isa<ap::BitsType>(lt)) {
    if (isa<ap::IntType>(rt) && (op == Binop::Add || op == Binop::Sub)) {
      Value width = ap::BitsWidthOp::create(b, loc, lhs);
      rhs = ap::IntExtractOp::create(b, loc, rhs, intConst(0), width);
      rt = rhs.getType();
    }
    if (isa<ap::BitsType>(rt)) {
      switch (op) {
      case Binop::Add:
        return ap::BitsAddOp::create(b, loc, lhs, rhs);
      case Binop::Sub:
        return ap::BitsSubOp::create(b, loc, lhs, rhs);
      case Binop::And:
        return ap::BitsAndOp::create(b, loc, lhs, rhs);
      case Binop::Or:
        return ap::BitsOrOp::create(b, loc, lhs, rhs);
      case Binop::Xor:
        return ap::BitsXorOp::create(b, loc, lhs, rhs);
      case Binop::Bic:
        return ap::BitsAndOp::create(b, loc, lhs,
                                     ap::BitsNotOp::create(b, loc, rhs));
      case Binop::BVConcat:
        return ap::BitsConcatOp::create(b, loc, ValueRange{lhs, rhs});
      case Binop::Eq:
      case Binop::Ne:
        return ap::BitsCmpOp::create(b, loc, *predicate, lhs, rhs);
      default:
        break;
      }
    }
  }

  if (lt.isInteger(1) && rt.isInteger(1)) {
    if (op == Binop::Eq || op == Binop::BEq)
      return arith::CmpIOp::create(b, loc, arith::CmpIPredicate::eq, lhs, rhs);
    if (op == Binop::Ne)
      return arith::CmpIOp::create(b, loc, arith::CmpIPredicate::ne, lhs, rhs);
  }

  if (isEquality && isa<ISA::EnumType>(lt) && lt == rt) {
    Value eq = ISA::EnumEqOp::create(b, loc, lhs, rhs);
    return op == Binop::Eq ? eq : noti(eq);
  }

  if (isEquality && isa<ISA::StringType>(lt) && lt == rt) {
    Value eq = ISA::StringEqOp::create(b, loc, lhs, rhs);
    return op == Binop::Eq ? eq : noti(eq);
  }

  return fail("unsupported operands for a binary operator", b.getI1Type());
}

Value BodyImporter::unop(const asl::UnopExpr *e) {
  Value operand = expr(e->operand);
  Type type = operand.getType();
  switch (e->op) {
  case asl::Unop::Neg:
    if (isa<ap::IntType>(type))
      return ap::IntNegOp::create(b, loc, operand);
    if (isa<ap::RealType>(type))
      return ap::RealNegOp::create(b, loc, operand);
    break;
  case asl::Unop::BNot:
    if (type.isInteger(1))
      return noti(operand);
    break;
  case asl::Unop::Not:
    if (isa<ap::BitsType>(type))
      return ap::BitsNotOp::create(b, loc, operand);
    break;
  }
  return fail("unsupported operand for a unary operator", type);
}

Value BodyImporter::toString(Value value) {
  if (isa<ISA::StringType>(value.getType()))
    return value;
  return ISA::ToStringOp::create(b, loc, value);
}

/// Returns whether an integer lies in one of the ranges given by pairs of
/// bounds.
Value BodyImporter::membership(Value value, ArrayRef<Value> bounds) {
  Value result = boolConst(false);
  for (size_t k = 0; k + 1 < bounds.size(); k += 2) {
    Value above = icmp(Predicate::ge, value, bounds[k]);
    Value below = icmp(Predicate::le, value, bounds[k + 1]);
    result = ori(result, andi(above, below));
  }
  return result;
}

/// Checks that a value belongs to a type and records the asserted fact. The
/// type is evaluated here, as the reference interpreter does. Within a fact the
/// check only guards the fact, so the operand gets no fact of its own.
Value BodyImporter::atc(Value value, const asl::Type *type) {
  auto [t, name] = m.resolve(type);
  if (!t)
    return fail("cannot resolve the type of a type assertion", value.getType());
  if (auto *i = dyn_cast<asl::IntType>(t)) {
    if (i->constraintKind != asl::IntType::ConstraintKind::WellConstrained)
      return value;
    SmallVector<Value> bounds = intBounds(i);
    check(membership(value, bounds), ISA::ErrorCode::TAF,
          "type assertion failed");
    if (factConditions)
      return value;
    return ap::IntAssumeOp::create(b, loc, value, bounds, /*asserted=*/true);
  }
  if (auto *bits = dyn_cast<asl::BitsType>(t)) {
    Value width = expr(bits->width);
    check(icmp(Predicate::eq, ap::BitsWidthOp::create(b, loc, value), width),
          ISA::ErrorCode::TAF, "type assertion failed");
    if (factConditions)
      return value;
    return ap::BitsAssumeWidthOp::create(b, loc, value, width,
                                         /*asserted=*/true);
  }
  if (auto *tuple = dyn_cast<asl::TupleType>(t))
    for (auto [i, element] : llvm::enumerate(tuple->elements))
      atc(fieldOf(value, std::to_string(i)), element);
  return value;
}

/// Creates an unspecified value of a type. The type is evaluated here, and a
/// type with no values is a dynamic error.
Value BodyImporter::arbitrary(const asl::Type *type) {
  Type converted = m.convert(type);
  if (!converted)
    return fail("cannot convert the type of ARBITRARY");
  SmallVector<Value> shape;
  SmallVector<int64_t> ranges;
  Value nonEmpty = shapeOf(type, shape, ranges);
  if (!matchPattern(nonEmpty, m_One()))
    check(nonEmpty, ISA::ErrorCode::AET, "ARBITRARY of an empty type");
  return ISA::ArbitraryOp::create(
      b, loc, converted, shape,
      ranges.empty() ? DenseI64ArrayAttr() : b.getDenseI64ArrayAttr(ranges));
}

/// Returns whether evaluating the shape of a type emits any operation.
bool BodyImporter::needsShape(const asl::Type *type) {
  auto [t, name] = m.resolve(type);
  if (!t)
    return false;
  if (auto *i = dyn_cast<asl::IntType>(t))
    return i->constraintKind == asl::IntType::ConstraintKind::WellConstrained;
  if (isa<asl::BitsType, asl::ArrayType>(t))
    return true;
  if (auto *tuple = dyn_cast<asl::TupleType>(t))
    return llvm::any_of(tuple->elements,
                        [&](const asl::Type *e) { return needsShape(e); });
  if (auto *record = dyn_cast<asl::StructuredType>(t))
    return llvm::any_of(record->fields, [&](const asl::Field &f) {
      return needsShape(f.type);
    });
  return false;
}

/// Evaluates the shape of a type for ARBITRARY, in the operand order of
/// isa.arbitrary, and returns whether the type has a value, which the
/// components of an aggregate check themselves. The type is evaluated in the
/// order of the reference interpreter. The constraints of an
/// integer are evaluated until one has a value, and the element type of an
/// array only when the array is not empty. The ranges of the later
/// constraints of an integer are evaluated again without dynamic errors when
/// they have no calls, so that the shape covers the whole type, and are
/// otherwise empty when the interpreter does not reach them.
Value BodyImporter::shapeOf(const asl::Type *type,
                            SmallVectorImpl<Value> &shape,
                            SmallVectorImpl<int64_t> &ranges) {
  auto [t, name] = m.resolve(type);
  if (!t)
    return boolConst(true);
  if (auto *i = dyn_cast<asl::IntType>(t)) {
    if (i->constraintKind != asl::IntType::ConstraintKind::WellConstrained) {
      ranges.push_back(0);
      return boolConst(true);
    }
    ranges.push_back(i->constraints.size());
    Value found;
    SmallVector<std::pair<Value, Value>> reached;
    for (const asl::IntConstraint &c : i->constraints) {
      if (found && matchPattern(found, m_One())) {
        reached.push_back({intConst(1), intConst(0)});
        continue;
      }
      Block *join = nullptr;
      if (found) {
        Block *next = newBlock();
        join = newBlock();
        for (int k = 0; k < 2; ++k)
          join->addArgument(intType(), loc);
        join->addArgument(b.getI1Type(), loc);
        cf::CondBranchOp::create(
            b, loc, found, join,
            ValueRange{intConst(1), intConst(0), boolConst(true)}, next,
            ValueRange{});
        b.setInsertionPointToEnd(next);
      }
      Value low = expr(c.low);
      Value high = c.isRange ? expr(c.high) : low;
      Value nonEmpty =
          c.isRange ? icmp(Predicate::le, low, high) : boolConst(true);
      if (join) {
        branch(join, {low, high, nonEmpty});
        continueAt(join);
        low = join->getArgument(0);
        high = join->getArgument(1);
        nonEmpty = join->getArgument(2);
      }
      reached.push_back({low, high});
      found = nonEmpty;
    }
    for (size_t k = 0; k < i->constraints.size(); ++k) {
      const asl::IntConstraint &c = i->constraints[k];
      auto [low, high] = reached[k];
      if (k > 0 && resolvable(c.low, /*here=*/true) &&
          (!c.isRange || resolvable(c.high, /*here=*/true))) {
        SmallVector<Value> conditions;
        low = unchecked(conditions, [&] { return expr(c.low); });
        high = c.isRange ? unchecked(conditions, [&] { return expr(c.high); })
                         : low;
        low = guarded(low, conditions, intConst(1));
        high = guarded(high, conditions, intConst(0));
      }
      shape.push_back(low);
      shape.push_back(high);
    }
    return found;
  }
  if (auto *bits = dyn_cast<asl::BitsType>(t)) {
    Value width = expr(bits->width);
    shape.push_back(width);
    return icmp(Predicate::ge, width, intConst(0));
  }
  if (auto *array = dyn_cast<asl::ArrayType>(t)) {
    Value length = arrayLength(array->length);
    shape.push_back(length);
    Value nonNegative = icmp(Predicate::ge, length, intConst(0));
    if (!needsShape(array->element)) {
      shapeOf(array->element, shape, ranges);
      return nonNegative;
    }
    Block *before = b.getInsertionBlock();
    Block *elements = newBlock();
    Block *join = newBlock();
    b.setInsertionPointToEnd(elements);
    SmallVector<Value> elementShape;
    Value element = shapeOf(array->element, elementShape, ranges);
    join->addArgument(b.getI1Type(), loc);
    for (size_t k = 0; k < elementShape.size(); ++k)
      join->addArgument(intType(), loc);
    SmallVector<Value> args{element};
    args.append(elementShape);
    branch(join, args);
    // An empty array has no elements, so any shape describes them.
    b.setInsertionPointToEnd(before);
    SmallVector<Value> skipped{nonNegative};
    skipped.append(elementShape.size(), intConst(0));
    cf::CondBranchOp::create(b, loc, icmp(Predicate::gt, length, intConst(0)),
                             elements, ValueRange{}, join, skipped);
    continueAt(join);
    for (BlockArgument arg : join->getArguments().drop_front())
      shape.push_back(arg);
    return join->getArgument(0);
  }
  // The components of an aggregate are evaluated in order, and an empty one
  // is an error before the next is evaluated. The shape follows the
  // structure, which sorts the fields of a record by name.
  SmallVector<std::pair<StringRef, const asl::Type *>> components;
  if (auto *tuple = dyn_cast<asl::TupleType>(t))
    for (const asl::Type *element : tuple->elements)
      components.push_back({"", element});
  else if (auto *record = dyn_cast<asl::StructuredType>(t))
    for (const asl::Field &f : record->fields)
      components.push_back({f.name, f.type});
  struct Component {
    StringRef name;
    SmallVector<Value> shape;
    SmallVector<int64_t> ranges;
  };
  SmallVector<Component> evaluated;
  for (auto [name, componentType] : components) {
    Component &c = evaluated.emplace_back();
    c.name = name;
    Value nonEmpty = shapeOf(componentType, c.shape, c.ranges);
    if (!matchPattern(nonEmpty, m_One()))
      check(nonEmpty, ISA::ErrorCode::AET, "ARBITRARY of an empty type");
  }
  if (isa<asl::StructuredType>(t))
    llvm::stable_sort(evaluated, [](const Component &a, const Component &b) {
      return a.name < b.name;
    });
  for (const Component &c : evaluated) {
    shape.append(c.shape);
    ranges.append(c.ranges);
  }
  return boolConst(true);
}

/// Returns whether a function of the specification, outside the standard
/// library, has an operation of its own.
static bool isSpecificationBuiltin(StringRef name) {
  return name.split('-').first == "PolynomialMult";
}

std::optional<Value> BodyImporter::call(const asl::Call &call,
                                        const asl::Expr *e) {
  auto declIt = m.funcDecls.find(call.name);
  auto funcIt = m.funcs.find(call.name);
  if (declIt == m.funcDecls.end() || funcIt == m.funcs.end())
    return fail("call to unknown subprogram " + call.name);
  SmallVector<Value> operands;
  for (const asl::Expr *param : call.params)
    operands.push_back(expr(param));
  if (declIt->second->builtin)
    if (std::optional<Value> result = lowMask(call, operands))
      return e ? refine(*result, e->type) : *result;
  SmallVector<Value> args;
  for (const asl::Expr *arg : call.args)
    args.push_back(expr(arg));
  if (declIt->second->builtin || isSpecificationBuiltin(call.name))
    if (std::optional<Value> result = builtin(call.name, operands, args))
      return e ? refine(*result, e->type) : *result;
  if (!declIt->second->body) {
    Value result = primitive(call.name, args);
    return e ? refine(result, e->type) : result;
  }
  operands.append(args);

  func::FuncOp callee = funcIt->second;
  FunctionType type = callee.getFunctionType();
  if (!llvm::equal(type.getInputs(), ValueRange(operands).getTypes()))
    return fail("arguments do not match the signature of " + call.name);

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
  return e ? refineResult(results[0], e->type) : results[0];
}

/// Imports `ZeroExtend{N}(Ones{k})` as the mask of the `k` low bits of `N`,
/// with the checks of both definitions, so that no bitvector has the width
/// `k`. Returns nullopt for other calls.
std::optional<Value> BodyImporter::lowMask(const asl::Call &call,
                                           ArrayRef<Value> params) {
  if (call.name.split('-').first != "ZeroExtend" || params.size() != 2 ||
      call.args.size() != 1)
    return std::nullopt;
  auto *inner = dyn_cast<asl::CallExpr>(call.args[0]);
  if (!inner || inner->call.name.split('-').first != "Ones" ||
      inner->call.params.size() != 1 || !inner->call.args.empty())
    return std::nullopt;
  auto decl = m.funcDecls.find(inner->call.name);
  if (decl == m.funcDecls.end() || !decl->second->builtin)
    return std::nullopt;
  Value k = expr(inner->call.params[0]);
  check(icmp(Predicate::ge, k, intConst(0)), ISA::ErrorCode::BI,
        "slice out of range");
  Value n = params[0];
  check(icmp(Predicate::ge, n, params[1]), ISA::ErrorCode::DAF,
        "assertion failed");
  Value one =
      ap::BitsConstantOp::create(b, loc, ap::BitsAttr::get(ctx, APInt(1, 1)));
  Value ones = ap::BitsReplicateOp::create(b, loc, one, n);
  return ap::BitsNotOp::create(b, loc, ap::BitsShlOp::create(b, loc, ones, k))
      .getResult();
}

/// Imports a call to a function of the standard library that has an
/// operation of its own, with the checks of its ASL definition, or returns
/// nullopt for other functions.
std::optional<Value> BodyImporter::builtin(StringRef name,
                                           ArrayRef<Value> params,
                                           ArrayRef<Value> args) {
  StringRef base = name.split('-').first;
  auto isInt = [](Value v) { return isa<ap::IntType>(v.getType()); };
  auto isBits = [](Value v) { return isa<ap::BitsType>(v.getType()); };
  if ((base == "Min" || base == "Max") && args.size() == 2 && isInt(args[0]) &&
      isInt(args[1])) {
    if (base == "Min")
      return ap::IntMinOp::create(b, loc, args[0], args[1]).getResult();
    return ap::IntMaxOp::create(b, loc, args[0], args[1]).getResult();
  }
  if (base == "ILog2" && args.size() == 1 &&
      isa<ap::RealType>(args[0].getType())) {
    Value zero = ap::RealConstantOp::create(
        b, loc, ap::RealAttr::get(ctx, APInt(2, 0), APInt(2, 1)));
    check(ap::RealCmpOp::create(b, loc, Predicate::ne, args[0], zero),
          ISA::ErrorCode::DAF, "assertion failed");
    return ap::RealILog2Op::create(b, loc, args[0]).getResult();
  }
  if (base == "Abs" && args.size() == 1 && isInt(args[0]))
    return ap::IntAbsOp::create(b, loc, args[0]).getResult();
  if ((base == "LSL" || base == "LSR" || base == "ASR" || base == "ROR" ||
       base == "ROL") &&
      params.size() == 1 && args.size() == 2 && isBits(args[0]) &&
      isInt(args[1])) {
    Value x = args[0], amount = args[1];
    check(icmp(Predicate::ge, amount, intConst(0)), ISA::ErrorCode::DAF,
          "assertion failed");
    if (base == "LSL")
      return ap::BitsShlOp::create(b, loc, x, amount).getResult();
    if (base == "LSR")
      return ap::BitsLShrOp::create(b, loc, x, amount).getResult();
    if (base == "ASR") {
      check(icmp(Predicate::gt, params[0], intConst(0)), ISA::ErrorCode::TAF,
            "type assertion failed");
      return ap::BitsAShrOp::create(b, loc, x, amount).getResult();
    }
    if (base == "ROR")
      return ap::BitsRotrOp::create(b, loc, x, amount).getResult();
    return ap::BitsRotlOp::create(b, loc, x, amount).getResult();
  }
  if ((base == "ZeroExtend" || base == "SignExtend" || base == "Replicate") &&
      params.size() == 2 && args.size() == 1 && isBits(args[0])) {
    Value n = params[0], m = params[1], x = args[0];
    if (base == "Replicate") {
      Value one = icmp(Predicate::eq, m, intConst(1));
      Value positive = icmp(Predicate::gt, m, intConst(0));
      Value remainder = ap::IntModOp::create(b, loc, n, m);
      Value exact = icmp(Predicate::eq, remainder, intConst(0));
      check(ori(one, andi(positive, exact)), ISA::ErrorCode::BO,
            "inexact division");
      check(icmp(Predicate::ge, n, intConst(0)), ISA::ErrorCode::BI,
            "slice out of range");
      return ap::BitsReplicateOp::create(b, loc, x, n).getResult();
    }
    check(icmp(Predicate::ge, n, m), ISA::ErrorCode::DAF, "assertion failed");
    if (base == "ZeroExtend")
      return ap::BitsZExtOp::create(b, loc, x, n).getResult();
    check(icmp(Predicate::gt, m, intConst(0)), ISA::ErrorCode::BI,
          "slice out of range");
    return ap::BitsSExtOp::create(b, loc, x, n).getResult();
  }
  if ((base == "HighestSetBit" || base == "HighestSetBitNZ" ||
       base == "LowestSetBit" || base == "LowestSetBitNZ" ||
       base == "BitCount") &&
      params.size() == 1 && args.size() == 1 && isBits(args[0])) {
    Value x = args[0];
    if (base.ends_with("NZ")) {
      Value value = ap::BitsToUIntOp::create(b, loc, x);
      check(icmp(Predicate::ne, value, intConst(0)), ISA::ErrorCode::DAF,
            "assertion failed");
    }
    if (base.starts_with("Highest"))
      return ap::BitsHighestSetBitOp::create(b, loc, x).getResult();
    if (base.starts_with("Lowest"))
      return ap::BitsLowestSetBitOp::create(b, loc, x).getResult();
    return ap::BitsCountOnesOp::create(b, loc, x).getResult();
  }
  if (base == "PolynomialMult" && params.size() == 2 && args.size() == 2 &&
      isBits(args[0]) && isBits(args[1]))
    return ap::BitsClmulOp::create(b, loc, args[0], args[1]).getResult();
  // The alignments of bitvectors to powers of two keep or clear the bits
  // below a mask of ones shifted by the exponent.
  if ((base == "AlignDown" || base == "AlignUp" || base == "AlignDownP2" ||
       base == "AlignUpP2" || base == "IsAlignedP2") &&
      params.size() == 1 && args.size() == 2 && isBits(args[0]) &&
      isInt(args[1])) {
    Value n = params[0], x = args[0], y = args[1];
    Value one =
        ap::BitsConstantOp::create(b, loc, ap::BitsAttr::get(ctx, APInt(1, 1)));
    Value ones = ap::BitsReplicateOp::create(b, loc, one, n);
    Value mask = ap::BitsShlOp::create(b, loc, ones, y);
    Value low = ap::BitsNotOp::create(b, loc, mask);
    auto isZero = [&](Value v) {
      Value value = ap::BitsToUIntOp::create(b, loc, v);
      return icmp(Predicate::eq, value, intConst(0));
    };
    Value high = ap::IntSubOp::create(b, loc, n, y);
    if (base == "AlignDown") {
      checkSlice(x, y, high);
      return ap::BitsAndOp::create(b, loc, x, mask).getResult();
    }
    Value up = ap::BitsAndOp::create(
        b, loc, ap::BitsAddOp::create(b, loc, x, low), mask);
    if (base == "AlignUp") {
      checkSlice(x, intConst(0), y);
      Value aligned = isZero(ap::BitsAndOp::create(b, loc, x, low));
      check(ori(aligned, sliceInside(x, y, high)), ISA::ErrorCode::BI,
            "slice out of range");
      return up;
    }
    Value nZero = icmp(Predicate::eq, n, intConst(0));
    if (base == "IsAlignedP2") {
      Value trivial = ori(nZero, icmp(Predicate::eq, y, intConst(0)));
      Value inside = sliceInside(x, intConst(0), y);
      check(ori(trivial, inside), ISA::ErrorCode::BI, "slice out of range");
      return isZero(ap::BitsAndOp::create(b, loc, x, low));
    }
    Value trivial = ori(nZero, icmp(Predicate::eq, n, y));
    Value inside = sliceInside(x, y, high);
    check(ori(trivial, inside), ISA::ErrorCode::BI, "slice out of range");
    if (base == "AlignDownP2")
      return ap::BitsAndOp::create(b, loc, x, mask).getResult();
    return up;
  }
  return std::nullopt;
}

Value BodyImporter::primitive(StringRef name, ArrayRef<Value> args) {
  if (args.size() != 1)
    return fail("unsupported primitive " + name);
  Value x = args[0];
  if (name == "UInt" && isa<ap::BitsType>(x.getType()))
    return ap::BitsToUIntOp::create(b, loc, x);
  if (name == "SInt" && isa<ap::BitsType>(x.getType())) {
    Value width = ap::BitsWidthOp::create(b, loc, x);
    check(icmp(Predicate::gt, width, intConst(0)), ISA::ErrorCode::DAF,
          "SInt of an empty bitvector");
    return ap::BitsToSIntOp::create(b, loc, x);
  }
  if (name == "FloorLog2" && isa<ap::IntType>(x.getType())) {
    check(icmp(Predicate::gt, x, intConst(0)), ISA::ErrorCode::DAF,
          "FloorLog2 of a non-positive value");
    return ap::IntFloorLog2Op::create(b, loc, x);
  }
  if (isa<ap::RealType>(x.getType())) {
    if (name == "RoundDown")
      return ap::RealFloorOp::create(b, loc, x);
    if (name == "RoundUp")
      return ap::RealCeilOp::create(b, loc, x);
    if (name == "RoundTowardsZero")
      return ap::RealTruncOp::create(b, loc, x);
  }
  return fail("unsupported primitive " + name);
}

std::pair<Value, Value> BodyImporter::slice(const asl::Slice &s) {
  switch (s.kind) {
  case asl::Slice::Kind::Single:
    return {index(s.first), intConst(1)};
  case asl::Slice::Kind::Range: {
    Value high = index(s.first);
    Value low = index(s.second);
    Value difference = ap::IntSubOp::create(b, loc, high, low);
    Value width = add(difference, intConst(1));
    return {low, width};
  }
  case asl::Slice::Kind::Length:
    return {index(s.first), index(s.second)};
  case asl::Slice::Kind::Star: {
    Value factor = index(s.first);
    Value length = index(s.second);
    return {ap::IntMulOp::create(b, loc, factor, length), length};
  }
  }
  return {fail("unknown slice"), intConst(0)};
}

/// Evaluates an index or slice bound, reusing its value when it belongs to
/// the current assignment target and was evaluated before the assignment.
Value BodyImporter::index(const asl::Expr *e) {
  auto it = indexCache.find(e);
  if (it != indexCache.end())
    return it->second;
  bool record = std::exchange(preparing, false);
  Value value = expr(e);
  preparing = record;
  if (record)
    indexCache[e] = value;
  return value;
}

/// Checks that the slice of the given start and width lies in a bitvector.
void BodyImporter::checkSlice(Value bits, Value lo, Value width) {
  check(sliceInside(bits, lo, width), ISA::ErrorCode::BI, "slice out of range");
}

/// Returns whether the slice of the given start and width lies in a
/// bitvector. As in the reference interpreter, an empty slice must still
/// start inside the bitvector.
Value BodyImporter::sliceInside(Value bits, Value lo, Value width) {
  Value zero = intConst(0);
  Value size = ap::BitsWidthOp::create(b, loc, bits);
  Value fits = icmp(Predicate::le, add(lo, width), size);
  Value nonempty = icmp(Predicate::gt, width, zero);
  Value starts = icmp(Predicate::lt, lo, size);
  Value inside = andi(fits, ori(nonempty, starts));
  Value loValid = icmp(Predicate::ge, lo, zero);
  Value widthValid = icmp(Predicate::ge, width, zero);
  return andi(andi(loValid, widthValid), inside);
}

Value BodyImporter::extractBits(Value bits, Value lo, Value width) {
  checkSlice(bits, lo, width);
  return ap::BitsExtractOp::create(b, loc, bits, lo, width);
}

Value BodyImporter::insertBits(Value bits, Value lo, Value value) {
  checkSlice(bits, lo, ap::BitsWidthOp::create(b, loc, value));
  return ap::BitsInsertOp::create(b, loc, bits, lo, value);
}

Value BodyImporter::sliceValue(Value base, ArrayRef<asl::Slice> slices) {
  bool isInt = isa<ap::IntType>(base.getType());
  if (!isInt && !isa<ap::BitsType>(base.getType()))
    return fail("slice of a value that is not a bitvector or an integer",
                ap::BitsType::get(ctx));
  // Every bound is evaluated before any slice is checked.
  SmallVector<std::pair<Value, Value>> ranges;
  for (const asl::Slice &s : slices)
    ranges.push_back(slice(s));
  SmallVector<Value> parts;
  for (auto [lo, width] : ranges) {
    if (isInt) {
      Value zero = intConst(0);
      Value loValid = icmp(Predicate::ge, lo, zero);
      Value widthValid = icmp(Predicate::ge, width, zero);
      check(andi(loValid, widthValid), ISA::ErrorCode::BI,
            "slice out of range");
      parts.push_back(ap::IntExtractOp::create(b, loc, base, lo, width));
    } else {
      parts.push_back(extractBits(base, lo, width));
    }
  }
  if (parts.size() == 1)
    return parts.front();
  return ap::BitsConcatOp::create(b, loc, parts);
}

Value BodyImporter::arrayGet(Value array, Value i) {
  auto type = dyn_cast<ISA::ArrayType>(array.getType());
  if (!type)
    return fail("index into a value that is not an array");
  if (isa<ISA::EnumType>(i.getType()))
    i = ISA::EnumIndexOp::create(b, loc, i);
  Value length = ISA::ArrayLengthOp::create(b, loc, array);
  Value nonnegative = icmp(Predicate::ge, i, intConst(0));
  Value below = icmp(Predicate::lt, i, length);
  check(andi(nonnegative, below), ISA::ErrorCode::BI,
        "array index out of range");
  return ISA::ArrayGetOp::create(b, loc, array, i);
}

Value BodyImporter::fieldOf(Value record, StringRef field) {
  auto type = dyn_cast<hw::StructType>(record.getType());
  if (!type || !type.getFieldType(field))
    return fail("access to an unknown field " + field);
  return hw::StructExtractOp::create(b, loc, record, field);
}

Value BodyImporter::concatFields(Value record, ArrayRef<StringRef> fields) {
  SmallVector<Value> parts;
  for (StringRef field : fields)
    parts.push_back(fieldOf(record, field));
  if (parts.size() == 1)
    return parts.front();
  return ap::BitsConcatOp::create(b, loc, parts);
}

Value BodyImporter::collection(StringRef name) {
  auto it = m.globals.find(name);
  if (it == m.globals.end())
    return fail("unknown collection " + name);
  return readVar(name, nullptr);
}

Value BodyImporter::pattern(Value subject, const asl::Pattern &p) {
  switch (p.kind) {
  case asl::Pattern::Kind::All:
    return boolConst(true);
  case asl::Pattern::Kind::Single:
    return binop(asl::Binop::Eq, subject, expr(p.first));
  case asl::Pattern::Kind::Geq:
    return binop(asl::Binop::Ge, subject, expr(p.first));
  case asl::Pattern::Kind::Leq:
    return binop(asl::Binop::Le, subject, expr(p.first));
  case asl::Pattern::Kind::Range: {
    Value above = binop(asl::Binop::Ge, subject, expr(p.first));
    Value below = binop(asl::Binop::Le, subject, expr(p.second));
    return andi(above, below);
  }
  case asl::Pattern::Kind::Mask: {
    unsigned width = p.mask.size();
    APInt care = width ? APInt(width, 0) : APInt::getZeroWidth();
    APInt bits = care;
    for (unsigned i = 0; i < width; ++i) {
      char c = p.mask[width - 1 - i];
      if (c != 'x')
        care.setBit(i);
      if (c == '1')
        bits.setBit(i);
    }
    Value careValue =
        ap::BitsConstantOp::create(b, loc, ap::BitsAttr::get(ctx, care));
    Value bitsValue =
        ap::BitsConstantOp::create(b, loc, ap::BitsAttr::get(ctx, bits));
    Value masked = ap::BitsAndOp::create(b, loc, subject, careValue);
    return ap::BitsCmpOp::create(b, loc, Predicate::eq, masked, bitsValue);
  }
  }
  return fail("unknown pattern", b.getI1Type());
}

Value BodyImporter::record(const asl::RecordExpr *e) {
  auto type = dyn_cast_or_null<hw::StructType>(m.convert(e->recordType));
  if (!type)
    return fail("cannot convert the type of a record");
  // Field values are evaluated in source order and then placed in the order
  // of the structure.
  llvm::StringMap<Value> values;
  for (const asl::FieldInit &init : e->fields)
    values[init.name] = expr(init.value);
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

Value BodyImporter::fill(Value length, Value value) {
  check(icmp(Predicate::ge, length, intConst(0)), ISA::ErrorCode::NAL,
        "negative array length");
  return ISA::ArrayFillOp::create(
      b, loc, ISA::ArrayType::get(ctx, value.getType()), length, value);
}

Value BodyImporter::tuple(ArrayRef<Value> elements) {
  SmallVector<std::pair<StringAttr, Type>> fields;
  for (auto [i, element] : llvm::enumerate(elements))
    fields.push_back({StringAttr::get(ctx, Twine(i)), element.getType()});
  return hw::StructCreateOp::create(b, loc, structType(ctx, fields), elements);
}

//===----------------------------------------------------------------------===//
// BodyImporter: statements
//===----------------------------------------------------------------------===//

void BodyImporter::scopedStmt(const asl::Stmt *s) {
  Scope scope(vars);
  stmt(s);
}

void BodyImporter::stmt(const asl::Stmt *s) {
  if (!s) {
    fail("missing statement");
    return;
  }
  ensureOpen();
  LocGuard guard(*this, s->loc);
  switch (s->kind) {
  case asl::Stmt::Kind::Pass:
  case asl::Stmt::Kind::Pragma:
    return;
  case asl::Stmt::Kind::Seq:
    for (const asl::Stmt *child : cast<asl::SeqStmt>(s)->stmts)
      stmt(child);
    return;
  case asl::Stmt::Kind::Decl:
    decl(cast<asl::DeclStmt>(s));
    return;
  case asl::Stmt::Kind::Assign: {
    auto *a = cast<asl::AssignStmt>(s);
    Value value = expr(a->rhs);
    indexCache.clear();
    // Revisions after EAC2 evaluate every index and slice of the target
    // before the first write. Earlier revisions read the base of each target
    // before evaluating its index, evaluate the indices of a nested target
    // again when writing back its base, and assign the elements of a
    // destructuring one at a time.
    if (m.program.getRevision() == asl::Revision::Dev) {
      preparing = true;
      prepare(a->lhs);
      preparing = false;
    }
    assign(a->lhs, value);
    indexCache.clear();
    return;
  }
  case asl::Stmt::Kind::Call:
    call(cast<asl::CallStmt>(s)->call, nullptr);
    return;
  case asl::Stmt::Kind::Return: {
    auto *r = cast<asl::ReturnStmt>(s);
    if (r->value)
      func::ReturnOp::create(b, loc, expr(r->value));
    else
      func::ReturnOp::create(b, loc);
    return;
  }
  case asl::Stmt::Kind::Cond:
    condStmt(cast<asl::CondStmt>(s));
    return;
  case asl::Stmt::Kind::Assert:
    check(expr(cast<asl::AssertStmt>(s)->cond), ISA::ErrorCode::DAF,
          "assertion failed");
    return;
  case asl::Stmt::Kind::For:
    forStmt(cast<asl::ForStmt>(s));
    return;
  case asl::Stmt::Kind::While:
    whileStmt(cast<asl::WhileStmt>(s));
    return;
  case asl::Stmt::Kind::Repeat:
    repeatStmt(cast<asl::RepeatStmt>(s));
    return;
  case asl::Stmt::Kind::Throw:
    throwStmt(cast<asl::ThrowStmt>(s));
    return;
  case asl::Stmt::Kind::Try:
    tryStmt(cast<asl::TryStmt>(s));
    return;
  case asl::Stmt::Kind::Print: {
    auto *p = cast<asl::PrintStmt>(s);
    SmallVector<Value> args;
    for (const asl::Expr *arg : p->args)
      args.push_back(expr(arg));
    ISA::PrintOp::create(b, loc, args, p->newline, p->debug);
    return;
  }
  case asl::Stmt::Kind::Unreachable:
    ISA::UnreachableOp::create(b, loc, "unreachable", ISA::ErrorCode::UNR);
    return;
  }
  fail("unknown statement");
}

void BodyImporter::decl(const asl::DeclStmt *s) {
  Value value =
      s->init ? expr(s->init) : fail("declaration without an initial value");
  if (s->declType && !s->isTuple)
    value = refine(value, s->declType);
  SmallVector<Value> values;
  if (s->isTuple) {
    auto *tuple =
        dyn_cast_or_null<asl::TupleType>(m.resolve(s->declType).first);
    for (unsigned i = 0; i < s->names.size(); ++i) {
      Value element = fieldOf(value, std::to_string(i));
      if (tuple && i < tuple->elements.size())
        element = refine(element, tuple->elements[i]);
      values.push_back(element);
    }
  } else {
    values.push_back(value);
  }
  for (auto [name, v] : llvm::zip(s->names, values)) {
    if (s->isLet) {
      bind(name, v, false);
      continue;
    }
    Value ref =
        var::LocalOp::create(b, loc, var::RefType::get(ctx, v.getType()));
    var::StoreOp::create(b, loc, v, ref);
    bind(name, ref, true);
  }
}

void BodyImporter::condStmt(const asl::CondStmt *s) {
  Block *join = newBlock();
  for (const asl::CondBranch &branchInfo : s->branches) {
    Value cond = expr(branchInfo.cond);
    Block *thenBlock = newBlock();
    Block *next = newBlock();
    cf::CondBranchOp::create(b, loc, cond, thenBlock, next);
    b.setInsertionPointToEnd(thenBlock);
    scopedStmt(branchInfo.body);
    branch(join);
    b.setInsertionPointToEnd(next);
  }
  scopedStmt(s->elseStmt);
  branch(join);
  continueAt(join);
}

/// Creates the iteration counter of a loop with a limit. A loop without a
/// limit has no counter.
BodyImporter::LoopLimit BodyImporter::loopLimit(const asl::Expr *limit) {
  if (!limit)
    return {};
  Value bound = expr(limit);
  Value counter =
      var::LocalOp::create(b, loc, var::RefType::get(ctx, intType()));
  var::StoreOp::create(b, loc, intConst(0), counter);
  return {counter, bound};
}

void BodyImporter::countIteration(const LoopLimit &limit) {
  if (!limit.counter)
    return;
  Value count = var::LoadOp::create(b, loc, limit.counter);
  Value next = add(count, intConst(1));
  var::StoreOp::create(b, loc, next, limit.counter);
  check(icmp(Predicate::le, next, limit.bound), ISA::ErrorCode::LE,
        "loop limit exceeded");
}

void BodyImporter::forStmt(const asl::ForStmt *s) {
  Value start = expr(s->start);
  Value end = expr(s->end);
  LoopLimit counter = loopLimit(s->limit);
  Value index = var::LocalOp::create(b, loc, var::RefType::get(ctx, intType()));
  var::StoreOp::create(b, loc, start, index);
  Block *header = newBlock();
  Block *body = newBlock();
  Block *exit = newBlock();
  branch(header);
  b.setInsertionPointToEnd(header);
  Value i = var::LoadOp::create(b, loc, index);
  Value inRange = icmp(s->down ? Predicate::ge : Predicate::le, i, end);
  cf::CondBranchOp::create(b, loc, inRange, body, exit);
  b.setInsertionPointToEnd(body);
  {
    Scope scope(vars);
    bind(s->indexName, i, false);
    countIteration(counter);
    stmt(s->body);
  }
  if (!terminated()) {
    Value step = intConst(s->down ? -1 : 1);
    var::StoreOp::create(b, loc, add(i, step), index);
    branch(header);
  }
  continueAt(exit);
}

void BodyImporter::whileStmt(const asl::WhileStmt *s) {
  LoopLimit counter = loopLimit(s->limit);
  Block *header = newBlock();
  Block *body = newBlock();
  Block *exit = newBlock();
  branch(header);
  b.setInsertionPointToEnd(header);
  Value cond = expr(s->cond);
  cf::CondBranchOp::create(b, loc, cond, body, exit);
  b.setInsertionPointToEnd(body);
  countIteration(counter);
  scopedStmt(s->body);
  branch(header);
  continueAt(exit);
}

void BodyImporter::repeatStmt(const asl::RepeatStmt *s) {
  LoopLimit counter = loopLimit(s->limit);
  Block *body = newBlock();
  Block *exit = newBlock();
  branch(body);
  b.setInsertionPointToEnd(body);
  countIteration(counter);
  {
    Scope scope(vars);
    stmt(s->body);
    ensureOpen();
    Value cond = expr(s->cond);
    cf::CondBranchOp::create(b, loc, cond, exit, body);
  }
  continueAt(exit);
}

void BodyImporter::throwStmt(const asl::ThrowStmt *s) {
  Value payload = expr(s->value);
  auto it = s->exceptionType ? m.exceptions.find(*s->exceptionType)
                             : m.exceptions.end();
  if (it == m.exceptions.end()) {
    fail("throw of an unknown exception type");
    return;
  }
  Value exception = ISA::ExceptionCreateOp::create(
      b, loc, FlatSymbolRefAttr::get(it->second.getSymNameAttr()), payload);
  if (handler)
    cf::BranchOp::create(b, loc, handler, exception);
  else
    ISA::ThrowOp::create(b, loc, exception);
}

void BodyImporter::tryStmt(const asl::TryStmt *s) {
  Block *outer = handler;
  Block *handlerBlock = newBlock();
  Value exception =
      handlerBlock->addArgument(ISA::ExceptionType::get(ctx), loc);
  Block *join = newBlock();
  handler = handlerBlock;
  scopedStmt(s->body);
  handler = outer;
  branch(join);

  continueAt(handlerBlock);
  for (const asl::Catcher &catcher : s->catchers) {
    auto it = m.exceptions.find(catcher.exceptionType);
    if (it == m.exceptions.end()) {
      fail("catch of an unknown exception type " + catcher.exceptionType);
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
      if (catcher.name) {
        Value payload = ISA::ExceptionPayloadOp::create(
            b, loc, it->second.getPayload(), exception, symbol);
        bind(*catcher.name, payload, false);
      }
      stmt(catcher.body);
    }
    branch(join);
    b.setInsertionPointToEnd(next);
  }
  if (s->otherwise) {
    scopedStmt(s->otherwise);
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

/// Evaluates the index and slice expressions of an assignment target, which
/// the assignment then reuses.
void BodyImporter::prepare(const asl::LExpr *le) {
  switch (le->kind) {
  case asl::LExpr::Kind::SetArray: {
    auto *s = cast<asl::SetArrayLExpr>(le);
    prepare(s->base);
    index(s->index);
    return;
  }
  case asl::LExpr::Kind::Slice: {
    auto *s = cast<asl::SliceLExpr>(le);
    prepare(s->base);
    for (const asl::Slice &sl : s->slices)
      slice(sl);
    return;
  }
  case asl::LExpr::Kind::SetField:
    prepare(cast<asl::SetFieldLExpr>(le)->base);
    return;
  case asl::LExpr::Kind::SetFields:
    prepare(cast<asl::SetFieldsLExpr>(le)->base);
    return;
  case asl::LExpr::Kind::Destructuring:
    for (const asl::LExpr *element :
         cast<asl::DestructuringLExpr>(le)->elements)
      prepare(element);
    return;
  default:
    return;
  }
}

Value BodyImporter::readLExpr(const asl::LExpr *le) {
  LocGuard guard(*this, le->loc);
  switch (le->kind) {
  case asl::LExpr::Kind::Var:
    return readVar(cast<asl::VarLExpr>(le)->name, nullptr);
  case asl::LExpr::Kind::SetField: {
    auto *s = cast<asl::SetFieldLExpr>(le);
    return fieldOf(readLExpr(s->base), s->field);
  }
  case asl::LExpr::Kind::SetArray: {
    auto *s = cast<asl::SetArrayLExpr>(le);
    Value base = readLExpr(s->base);
    return arrayGet(base, index(s->index));
  }
  case asl::LExpr::Kind::Slice: {
    auto *s = cast<asl::SliceLExpr>(le);
    return sliceValue(readLExpr(s->base), s->slices);
  }
  case asl::LExpr::Kind::SetFields: {
    auto *s = cast<asl::SetFieldsLExpr>(le);
    return concatFields(readLExpr(s->base), s->fields);
  }
  case asl::LExpr::Kind::SetCollectionFields: {
    auto *s = cast<asl::SetCollectionFieldsLExpr>(le);
    return concatFields(collection(s->collection), s->fields);
  }
  default:
    return fail("cannot read an assignment target");
  }
}

void BodyImporter::assign(const asl::LExpr *le, Value value) {
  LocGuard guard(*this, le->loc);
  switch (le->kind) {
  case asl::LExpr::Kind::Discard:
    return;
  case asl::LExpr::Kind::Var:
    writeVar(cast<asl::VarLExpr>(le)->name, value);
    return;
  case asl::LExpr::Kind::SetField: {
    auto *s = cast<asl::SetFieldLExpr>(le);
    Value old = readLExpr(s->base);
    auto type = dyn_cast<hw::StructType>(old.getType());
    if (!type || !type.getFieldType(s->field)) {
      fail("assignment to an unknown field " + s->field);
      return;
    }
    assign(s->base, hw::StructInjectOp::create(b, loc, old, s->field, value));
    return;
  }
  case asl::LExpr::Kind::SetArray: {
    auto *s = cast<asl::SetArrayLExpr>(le);
    Value old = readLExpr(s->base);
    Value i = index(s->index);
    if (!isa<ISA::ArrayType>(old.getType())) {
      fail("assignment to an element of a value that is not an array");
      return;
    }
    if (isa<ISA::EnumType>(i.getType()))
      i = ISA::EnumIndexOp::create(b, loc, i);
    Value length = ISA::ArrayLengthOp::create(b, loc, old);
    Value nonnegative = icmp(Predicate::ge, i, intConst(0));
    Value below = icmp(Predicate::lt, i, length);
    check(andi(nonnegative, below), ISA::ErrorCode::BI,
          "array index out of range");
    assign(s->base, ISA::ArraySetOp::create(b, loc, old, i, value));
    return;
  }
  case asl::LExpr::Kind::Slice: {
    auto *s = cast<asl::SliceLExpr>(le);
    Value old = readLExpr(s->base);
    if (!isa<ap::BitsType>(old.getType()) ||
        !isa<ap::BitsType>(value.getType())) {
      fail("slice assignment to a value that is not a bitvector");
      return;
    }
    SmallVector<std::pair<Value, Value>> ranges;
    for (const asl::Slice &sl : s->slices)
      ranges.push_back(slice(sl));
    for (size_t i = 0; i < ranges.size(); ++i)
      for (size_t j = i + 1; j < ranges.size(); ++j) {
        auto [lo1, w1] = ranges[i];
        auto [lo2, w2] = ranges[j];
        Value before = icmp(Predicate::le, add(lo1, w1), lo2);
        Value after = icmp(Predicate::le, add(lo2, w2), lo1);
        check(ori(before, after), ISA::ErrorCode::OSA, "overlapping slices");
      }
    // The last slice receives the least significant bits of the value. The
    // type checker makes the width of the value the sum of the slice widths,
    // so only the target slices are checked.
    Value offset = intConst(0);
    for (auto [lo, width] : llvm::reverse(ranges)) {
      Value piece = ap::BitsExtractOp::create(b, loc, value, offset, width);
      old = insertBits(old, lo, piece);
      offset = add(offset, width);
    }
    assign(s->base, old);
    return;
  }
  case asl::LExpr::Kind::SetFields: {
    auto *s = cast<asl::SetFieldsLExpr>(le);
    Value old = readLExpr(s->base);
    auto type = dyn_cast<hw::StructType>(old.getType());
    if (!type) {
      fail("field assignment to a value that is not a record");
      return;
    }
    for (auto [field, range] : llvm::zip(s->fields, s->ranges)) {
      if (!type.getFieldType(field)) {
        fail("assignment to an unknown field " + field);
        return;
      }
      Value lo = intConst(range.first);
      Value width = intConst(range.second);
      Value piece = extractBits(value, lo, width);
      old = hw::StructInjectOp::create(b, loc, old, field, piece);
    }
    assign(s->base, old);
    return;
  }
  case asl::LExpr::Kind::SetCollectionFields: {
    auto *s = cast<asl::SetCollectionFieldsLExpr>(le);
    Value old = collection(s->collection);
    auto type = dyn_cast<hw::StructType>(old.getType());
    if (!type) {
      fail("assignment to fields of an unknown collection");
      return;
    }
    for (auto [field, range] : llvm::zip(s->fields, s->ranges)) {
      if (!type.getFieldType(field)) {
        fail("assignment to an unknown field " + field);
        return;
      }
      Value lo = intConst(range.first);
      Value width = intConst(range.second);
      Value piece = extractBits(value, lo, width);
      old = hw::StructInjectOp::create(b, loc, old, field, piece);
    }
    writeVar(s->collection, old);
    return;
  }
  case asl::LExpr::Kind::Destructuring: {
    auto *s = cast<asl::DestructuringLExpr>(le);
    for (auto [i, element] : llvm::enumerate(s->elements))
      if (element->kind != asl::LExpr::Kind::Discard)
        assign(element, fieldOf(value, std::to_string(i)));
    return;
  }
  }
  fail("unknown assignment target");
}
