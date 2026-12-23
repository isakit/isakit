//===- Import.cpp - Import of typed Sail ASTs into MLIR -------------------===//
//
// The module importer indexes the definitions of the program and imports the
// functions that the roots reach, one body at a time, creating functions,
// globals, and configuration accessors as bodies refer to them. A function
// whose type parameters are types is imported once per instantiation of
// them. Expressions lower to cf blocks joining with block arguments, mutable
// locals to var locals, and patterns to tests that branch to the next arm.
//
// A union is a structure with a field named tag, an enumeration of the
// constructors, and one field for the payload of each constructor, where the
// fields of the inactive constructors are poison. A register is a var global
// whose initial value is unspecified, and a global let is a function without
// arguments that computes its value. The configuration is one global named
// config, a structure of every key the program reads, and each read calls an
// accessor of its key, whose body is created once every key is known.
//
// A construct that cannot be imported is reported once per body, and the body
// is dropped, so that the function or the global let becomes a declaration.
// A register whose type cannot be lowered is not created, and one whose shape
// cannot be evaluated starts as poison. A use of such a register traps at the
// innermost expression around it whose type lowers, as does a call to a
// function whose type cannot be lowered when the call has a type that lowers,
// and the rest of the body is imported.
//
//===----------------------------------------------------------------------===//

#include "isakit/Sail/Import.h"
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
#include "llvm/ADT/DenseSet.h"
#include "llvm/ADT/ScopedHashTable.h"
#include "llvm/ADT/StringSet.h"
#include "llvm/Support/Casting.h"

#include <map>

using namespace mlir;
namespace sail = isakit::sail;
namespace ap = isakit::ap;
namespace hw = circt::hw;
namespace ISA = isakit::isa;
namespace var = isakit::var;
using ap::Predicate;
using llvm::APInt;
using llvm::cast;
using llvm::dyn_cast;
using llvm::isa;

namespace {

/// The lowered types of the type variables of a function or a type.
using TypeSubst = llvm::StringMap<Type>;

class ModuleImporter;

/// The binding of an identifier in a body: an SSA value for an immutable
/// binding, or the reference of a var local.
struct Binding {
  Value value;
  bool isMutable = false;
};

/// Imports one body, the body of a function or the initializer of a global.
class BodyImporter {
public:
  BodyImporter(ModuleImporter &module, Region &region, mlir::Location loc,
               const TypeSubst &subst);

  ModuleImporter &m;
  MLIRContext *ctx;
  OpBuilder b;
  Region &region;
  mlir::Location loc;
  const TypeSubst &subst;
  /// The result type of the function, or null in an initializer.
  Type resultType;
  bool failed = false;
  /// Whether the body traps where it refers to a definition that could not be
  /// imported.
  bool partial = false;

  Value exp(const sail::Exp *e);
  Value expAt(const sail::Exp *e);
  void bindIrrefutable(const sail::Pat *p, Value v);
  void bindKids(const sail::Type *type, Value v);
  void bind(StringRef name, Value v, bool isMutable = false) {
    vars.insert(name, {v, isMutable});
  }
  Value fail(const Twine &message, Type type = {});
  Value unsupported(const Twine &message, Type type);
  bool terminated();
  Value unit();
  Value tuple(ArrayRef<Value> elements);
  Value unspecified(const sail::Type *t, Type type);

private:
  using Scope = llvm::ScopedHashTableScope<StringRef, Binding>;
  using KidScope = llvm::ScopedHashTableScope<StringRef, Value>;

  /// Sets the current location for the lifetime of a node being imported.
  class LocGuard {
  public:
    LocGuard(BodyImporter &body, const sail::Location &l);
    ~LocGuard() { body.loc = saved; }

  private:
    BodyImporter &body;
    mlir::Location saved;
  };

  llvm::ScopedHashTable<StringRef, Binding> vars;
  Scope topScope{vars};
  /// The values of the integer and boolean type variables in scope.
  llvm::ScopedHashTable<StringRef, Value> kids;
  KidScope topKidScope{kids};
  /// The block handling exceptions thrown in the current try body.
  Block *handler = nullptr;
  /// Poison values of each type, created at the start of the entry block.
  DenseMap<Type, Value> poisons;

  Type intType() { return ap::IntType::get(ctx); }
  Type lower(const sail::Type *t);
  Value intConst(const APInt &value);
  Value intConst(int64_t value) { return intConst(APInt(64, value, true)); }
  Value integer(const sail::Integer &value);
  Value boolConst(bool value);
  Value poison(Type type);
  Value icmp(Predicate predicate, Value lhs, Value rhs);
  Value andi(Value lhs, Value rhs);
  Value ori(Value lhs, Value rhs);
  Value noti(Value value);
  Value select(Value cond, Value lhs, Value rhs);
  Value equal(Value lhs, Value rhs);
  Value equalUnions(Value lhs, Value rhs);
  Value field(Value record, StringRef name);
  void check(Value condition, StringRef message);

  Block *newBlock();
  void ensureOpen();
  void branch(Block *dest, ValueRange args = {});
  void continueAt(Block *block);
  void test(Value cond, Block *failure);
  Value join(Block *block, Value v);

  Value literal(const sail::Lit &lit);
  Value readId(const sail::Id &id, Type type = {});
  Value nexp(const sail::Nexp *n, bool quiet = false);
  Value constraint(const sail::Constraint *c, bool quiet = false);
  Value typeArgNexp(const sail::TypeArg *arg, bool quiet);
  /// The type arguments of the type definitions that a refinement is inside,
  /// each with the arguments of the scope it was written in.
  struct RefineArgs
      : llvm::StringMap<std::pair<const sail::Type *, const RefineArgs *>> {};
  Value refine(Value v, const sail::Type *t);
  Value refineWith(Value v, const sail::Type *t, const RefineArgs &args,
                   unsigned depth);
  Value factNexp(const sail::TypeArg *arg);
  /// The operation before which a refinement evaluates the operands of its
  /// facts.
  Operation *factPoint = nullptr;
  /// The shape of the argument of a type parameter, evaluated where the
  /// parameter is bound, or none when it has no shape.
  struct Fragment {
    SmallVector<Value> shape;
    SmallVector<int64_t> ranges;
  };
  using TypeArgShapes = llvm::StringMap<std::optional<Fragment>>;
  bool shapeOf(const sail::Type *t, const TypeArgShapes &typeArgs,
               SmallVectorImpl<Value> &shape, SmallVectorImpl<int64_t> &ranges,
               unsigned depth = 0);
  Value widthOf(const sail::Annotation &annot);

  void matchPat(const sail::Pat *p, Value v, Block *failure);
  Value matchExp(const sail::MatchExp *e);
  Value tryExp(const sail::MatchExp *e);
  Value ifExp(const sail::IfExp *e);
  Value loopExp(const sail::LoopExp *e);
  Value forExp(const sail::ForExp *e);
  Value app(const sail::AppExp *e);
  Value construct(const sail::AppExp *e, StringRef ctor, ArrayRef<Value> args);
  Value shortCircuit(const sail::AppExp *e, bool isAnd);
  std::optional<Value> builtin(StringRef name, ArrayRef<Value> args,
                               const sail::AppExp *e);
  Value arbitrary(Type type, ArrayRef<Value> shape,
                  ArrayRef<int64_t> ranges = {});
  Value call(func::FuncOp callee, ArrayRef<Value> args);
  Value structExp(const sail::StructExp *e);
  Value vectorExp(const sail::ListExp *e);
  Value varExp(const sail::VarExp *e);
  void assign(const sail::LExp *le, Value v);
  Value readLExp(const sail::LExp *le);
  Value throwExp(Value payload);
  Value tdiv(Value lhs, Value rhs);
};

class ModuleImporter {
public:
  ModuleImporter(const sail::Program &program, MLIRContext &context,
                 const sail::ImportOptions &options)
      : program(program), ctx(&context), builder(&context), options(options) {}

  sail::ImportResult run();

  mlir::Location location(const sail::Location &l);
  Type lowerType(const sail::Type *t, const TypeSubst &subst,
                 unsigned depth = 0);
  Type unitType() { return hw::StructType::get(ctx, {}); }
  func::FuncOp getFunction(StringRef name,
                           ArrayRef<std::pair<StringRef, Type>> inst,
                           mlir::Location loc);
  var::GlobalOp getRegister(StringRef name);
  StringRef unlowerableRegister(const sail::Exp *e);
  bool importable(const sail::Exp *e, const TypeSubst &subst);
  bool unlowerableRegisterId(const sail::Id &id);
  func::FuncOp getLet(StringRef name);
  func::FuncOp configAccessor(ArrayRef<StringRef> path, Type type,
                              mlir::Location loc);
  ISA::ExceptionTypeOp exceptionType(mlir::Location loc);
  const sail::TypeDef *typeDef(StringRef name) { return typeDefs.lookup(name); }

  const sail::Program &program;
  MLIRContext *ctx;
  OpBuilder builder;
  const sail::ImportOptions &options;
  ModuleOp module;
  /// The name of the innermost type that the last failed lowering could not
  /// lower.
  std::string unlowered;
  /// The lowered types of unions.
  DenseSet<Type> unionTypes;
  /// Returns whether a function has no body in the module, as a function
  /// without a definition or a cut.
  bool isAbstract(StringRef name) {
    return !funDefs.count(name) || llvm::is_contained(options.cuts, name);
  }
  llvm::StringMap<const sail::ValSpec *> valSpecs;
  llvm::StringMap<const sail::FunDef *> funDefs;
  llvm::StringMap<const sail::TypeDef *> typeDefs;
  /// The union of each constructor and the enumeration of each label.
  llvm::StringMap<const sail::TypeDef *> ctorUnions;
  llvm::StringMap<const sail::TypeDef *> labelEnums;
  unsigned failures = 0;

private:
  struct PendingBody {
    func::FuncOp op;
    const sail::FunDef *def;
    const sail::ValSpec *spec;
    TypeSubst subst;
  };

  llvm::StringSet<> symbols;
  /// The functions, registers, and lets that failed to import, which are
  /// reported once.
  llvm::StringSet<> failedNames;
  llvm::StringMap<func::FuncOp> funcs;
  llvm::StringMap<const sail::RegisterDef *> registerDefs;
  llvm::StringMap<const sail::LetDef *> letDefs;
  llvm::StringMap<var::GlobalOp> registers;
  /// The function computing the value of each global let.
  llvm::StringMap<func::FuncOp> lets;
  std::vector<PendingBody> pending;
  std::map<std::string, Type> configFields;
  llvm::StringMap<func::FuncOp> configAccessors;
  ISA::ExceptionTypeOp exception;

  StringAttr uniqueSymbol(StringRef name);
  Type namedType(StringRef name, ArrayRef<const sail::TypeArg *> args,
                 const TypeSubst &subst, unsigned depth);
  void indexDefs();
  void collectConfig(const sail::Exp *e);
  /// The register whose type cannot be lowered that each expression refers
  /// to, or an empty name.
  DenseMap<const sail::Exp *, StringRef> unlowerableRefs;
  void importFunction(PendingBody &p);
  void importArguments(StringRef name);
  void finishConfig();
};

/// Returns whether a type mentions a type variable of kind Type.
bool mentions(const sail::Type *t, StringRef kid) {
  if (!t)
    return false;
  if (t->kind == sail::Type::Kind::Var)
    return t->kid == kid;
  if (llvm::any_of(t->types,
                   [&](const sail::Type *u) { return mentions(u, kid); }))
    return true;
  if (mentions(t->result, kid))
    return true;
  return llvm::any_of(t->args, [&](const sail::TypeArg *arg) {
    return arg->kind == sail::TypeArg::Kind::Type && mentions(arg->type, kid);
  });
}

/// Returns the name of an identifier.
std::string idName(const sail::Id &id) {
  switch (id.kind) {
  case sail::Id::Kind::Name:
    return id.name.str();
  case sail::Id::Kind::Operator:
    return ("operator " + id.name).str();
  case sail::Id::Kind::AndBool:
    return "and_bool";
  case sail::Id::Kind::OrBool:
    return "or_bool";
  }
  return "";
}

/// Returns the identifier bound by a pattern that binds one, looking through
/// type annotations.
std::optional<StringRef> boundName(const sail::Pat *p) {
  while (auto *t = dyn_cast<sail::TypPatNode>(p))
    p = t->pat;
  if (auto *id = dyn_cast<sail::IdPat>(p))
    if (id->id.kind == sail::Id::Kind::Name)
      return id->id.name;
  return std::nullopt;
}

} // namespace

//===----------------------------------------------------------------------===//
// ModuleImporter
//===----------------------------------------------------------------------===//

mlir::Location ModuleImporter::location(const sail::Location &l) {
  if (!l.isKnown())
    return UnknownLoc::get(ctx);
  return FileLineColLoc::get(ctx, program.getFiles()[l.file], l.startLine,
                             l.startCol + 1);
}

StringAttr ModuleImporter::uniqueSymbol(StringRef name) {
  std::string candidate = name.str();
  for (unsigned i = 1; !symbols.insert(candidate).second; ++i)
    candidate = (name + "_" + Twine(i)).str();
  return StringAttr::get(ctx, candidate);
}

Type ModuleImporter::lowerType(const sail::Type *t, const TypeSubst &subst,
                               unsigned depth) {
  if (!t || depth > 64) {
    unlowered = "nested type";
    return {};
  }
  switch (t->kind) {
  case sail::Type::Kind::InternalUnknown:
  case sail::Type::Kind::Fn:
  case sail::Type::Kind::Bidir:
    unlowered = "function type";
    return {};
  case sail::Type::Kind::Id:
    return namedType(idName(t->id), {}, subst, depth);
  case sail::Type::Kind::Var:
    if (Type type = subst.lookup(t->kid))
      return type;
    unlowered = t->kid.str();
    return {};
  case sail::Type::Kind::Tuple: {
    SmallVector<hw::StructType::FieldInfo> fields;
    for (auto [i, element] : llvm::enumerate(t->types)) {
      Type lowered = lowerType(element, subst, depth + 1);
      if (!lowered)
        return {};
      fields.push_back({StringAttr::get(ctx, Twine(i)), lowered});
    }
    return hw::StructType::get(ctx, fields);
  }
  case sail::Type::Kind::App:
    return namedType(idName(t->id), t->args, subst, depth);
  case sail::Type::Kind::Exist:
    return lowerType(t->result, subst, depth + 1);
  }
  return {};
}

Type ModuleImporter::namedType(StringRef name,
                               ArrayRef<const sail::TypeArg *> args,
                               const TypeSubst &subst, unsigned depth) {
  if (name == "bool" || name == "atom_bool")
    return IntegerType::get(ctx, 1);
  if (name == "unit")
    return unitType();
  if (name == "int" || name == "nat" || name == "atom" || name == "range" ||
      name == "implicit" || name == "itself")
    return ap::IntType::get(ctx);
  if (name == "string")
    return ISA::StringType::get(ctx);
  if (name == "real")
    return ap::RealType::get(ctx);
  if (name == "bit" || name == "bitvector" || name == "bits")
    return ap::BitsType::get(ctx);
  if (name == "list" || name == "register") {
    unlowered = name.str();
    return {};
  }
  if (name == "vector") {
    if (args.size() != 2 || args[1]->kind != sail::TypeArg::Kind::Type) {
      unlowered = name.str();
      return {};
    }
    Type element = lowerType(args[1]->type, subst, depth + 1);
    return element ? ISA::ArrayType::get(ctx, element) : Type();
  }
  const sail::TypeDef *td = typeDefs.lookup(name);
  if (!td) {
    unlowered = name.str();
    return {};
  }
  // The type parameters of the definition are bound to the lowered type
  // arguments. Parameters of other kinds do not affect the lowered type.
  TypeSubst inner;
  unsigned index = 0;
  for (const sail::QuantItem &q : td->quant) {
    if (q.isConstraint)
      continue;
    if (index >= args.size() ||
        (q.var.kind == sail::VarKind::Type &&
         args[index]->kind != sail::TypeArg::Kind::Type)) {
      unlowered = name.str();
      return {};
    }
    const sail::TypeArg *arg = args[index++];
    if (q.var.kind != sail::VarKind::Type)
      continue;
    Type lowered = lowerType(arg->type, subst, depth + 1);
    if (!lowered)
      return {};
    inner[q.var.kid] = lowered;
  }
  switch (td->kind) {
  case sail::TypeDef::Kind::Abbrev:
    if (td->abbrev->kind != sail::TypeArg::Kind::Type) {
      unlowered = name.str();
      return {};
    }
    return lowerType(td->abbrev->type, inner, depth + 1);
  case sail::TypeDef::Kind::Record: {
    SmallVector<hw::StructType::FieldInfo> fields;
    for (const sail::RecordField &f : td->fields) {
      Type lowered = lowerType(f.type, inner, depth + 1);
      if (!lowered)
        return {};
      fields.push_back({StringAttr::get(ctx, f.id.name), lowered});
    }
    return hw::StructType::get(ctx, fields);
  }
  case sail::TypeDef::Kind::Variant: {
    SmallVector<Attribute> labels;
    for (const sail::TypeUnion &tu : td->unions)
      labels.push_back(StringAttr::get(ctx, tu.id.name));
    SmallVector<hw::StructType::FieldInfo> fields;
    fields.push_back({StringAttr::get(ctx, "tag"),
                      ISA::EnumType::get(ctx, StringAttr::get(ctx, td->id.name),
                                         ArrayAttr::get(ctx, labels))});
    for (const sail::TypeUnion &tu : td->unions) {
      Type lowered = lowerType(tu.type, inner, depth + 1);
      if (!lowered)
        return {};
      fields.push_back({StringAttr::get(ctx, tu.id.name), lowered});
    }
    Type type = hw::StructType::get(ctx, fields);
    unionTypes.insert(type);
    return type;
  }
  case sail::TypeDef::Kind::Enum: {
    SmallVector<Attribute> labels;
    for (const sail::EnumMember &member : td->members)
      labels.push_back(StringAttr::get(ctx, member.id.name));
    return ISA::EnumType::get(ctx, StringAttr::get(ctx, td->id.name),
                              ArrayAttr::get(ctx, labels));
  }
  case sail::TypeDef::Kind::Bitfield:
    return hw::StructType::get(
        ctx, {{StringAttr::get(ctx, "bits"), ap::BitsType::get(ctx)}});
  case sail::TypeDef::Kind::Abstract:
    unlowered = name.str();
    return {};
  }
  return {};
}

void ModuleImporter::indexDefs() {
  for (const sail::Def *d : program.getDefs()) {
    if (auto *v = dyn_cast<sail::ValDef>(d)) {
      valSpecs[idName(v->spec->id)] = v->spec;
    } else if (auto *f = dyn_cast<sail::FunDefDef>(d)) {
      if (!f->funDef->clauses.empty())
        funDefs[idName(f->funDef->clauses.front()->id)] = f->funDef;
    } else if (auto *r = dyn_cast<sail::InternalMutrecDef>(d)) {
      for (const sail::FunDef *fun : r->funDefs)
        if (!fun->clauses.empty())
          funDefs[idName(fun->clauses.front()->id)] = fun;
    } else if (auto *t = dyn_cast<sail::TypeDefDef>(d)) {
      const sail::TypeDef *td = t->typeDef;
      typeDefs[idName(td->id)] = td;
      if (td->kind == sail::TypeDef::Kind::Variant)
        for (const sail::TypeUnion &tu : td->unions)
          ctorUnions[idName(tu.id)] = td;
      if (td->kind == sail::TypeDef::Kind::Enum)
        for (const sail::EnumMember &member : td->members)
          labelEnums[idName(member.id)] = td;
    } else if (auto *r = dyn_cast<sail::RegisterDef>(d)) {
      registerDefs[idName(r->id)] = r;
    } else if (auto *l = dyn_cast<sail::LetDef>(d)) {
      if (std::optional<StringRef> name = boundName(l->pat))
        letDefs[*name] = l;
    }
  }
}

func::FuncOp
ModuleImporter::getFunction(StringRef name,
                            ArrayRef<std::pair<StringRef, Type>> inst,
                            mlir::Location loc) {
  const sail::ValSpec *spec = valSpecs.lookup(name);
  if (!spec || spec->scheme.type->kind != sail::Type::Kind::Fn) {
    if (failedNames.insert(name).second) {
      emitError(loc) << "no function type for " << name;
      ++failures;
    }
    return {};
  }
  TypeSubst subst;
  std::string mangled = name.str();
  SmallVector<std::string> typeNames;
  for (const sail::QuantItem &q : spec->scheme.quant) {
    if (q.isConstraint || q.var.kind != sail::VarKind::Type)
      continue;
    // The type checker renames a type variable of the callee that clashes
    // with one in scope by prefixing it with 'fv and a number up to a hash.
    auto unrenamed = [](StringRef kid) -> std::string {
      size_t hash = kid.find('#');
      if (kid.starts_with("'fv") && hash != StringRef::npos)
        return ("'" + kid.substr(hash + 1)).str();
      return kid.str();
    };
    auto it = llvm::find_if(inst, [&](const std::pair<StringRef, Type> &b) {
      return b.first == q.var.kid || unrenamed(b.first) == q.var.kid;
    });
    if (it == inst.end() || !it->second) {
      if (failedNames.insert(name).second) {
        emitError(loc) << "no instantiation of " << q.var.kid
                       << " in a call of " << name;
        ++failures;
      }
      return {};
    }
    subst[q.var.kid] = it->second;
    std::string text;
    llvm::raw_string_ostream os(text);
    it->second.print(os);
    typeNames.push_back(text);
  }
  // An instantiation is named like an overload, after a hyphen, so that a
  // configuration names it by the name of the function.
  if (!typeNames.empty())
    mangled += "-<" + llvm::join(typeNames, ", ") + ">";
  if (func::FuncOp existing = funcs.lookup(mangled))
    return existing;
  if (failedNames.contains(mangled))
    return {};

  const sail::FunDef *def = funDefs.lookup(name);
  if (def && !def->clauses.empty() &&
      def->clauses.front()->defAnnot.loc.isKnown())
    loc = location(def->clauses.front()->defAnnot.loc);
  else if (spec->annot.loc.isKnown())
    loc = location(spec->annot.loc);
  const sail::Type *fnType = spec->scheme.type;
  SmallVector<Type> inputs;
  for (const sail::Type *arg : fnType->types)
    inputs.push_back(lowerType(arg, subst));
  Type result = lowerType(fnType->result, subst);
  if (!result || llvm::any_of(inputs, [](Type t) { return !t; })) {
    emitError(loc) << "cannot lower the type of " << name << " (" << unlowered
                   << ")";
    failedNames.insert(mangled);
    ++failures;
    return {};
  }
  OpBuilder::InsertionGuard guard(builder);
  builder.setInsertionPointToEnd(module.getBody());
  auto op = func::FuncOp::create(builder, loc, uniqueSymbol(mangled),
                                 FunctionType::get(ctx, inputs, {result}));
  funcs[mangled] = op;
  // A root that other roots cut keeps its body.
  bool cut = llvm::is_contained(options.cuts, name) &&
             !llvm::is_contained(options.roots, name);
  if (def && !cut) {
    pending.push_back({op, def, spec, std::move(subst)});
    return op;
  }
  op.setPrivate();
  if (!def) {
    // A function without a definition is supplied by the platform, so a
    // configuration may fix its result.
    op->setAttr("isa.override", StringAttr::get(ctx, "impdef"));
    // A result of an arbitrary type that no argument determines means that
    // the function never returns.
    if (fnType->result->kind == sail::Type::Kind::Var &&
        llvm::none_of(fnType->types, [&](const sail::Type *arg) {
          return mentions(arg, fnType->result->kid);
        }))
      op->setAttr("isa.qualifier", StringAttr::get(ctx, "noreturn"));
  }
  return op;
}

var::GlobalOp ModuleImporter::getRegister(StringRef name) {
  if (var::GlobalOp existing = registers.lookup(name))
    return existing;
  const sail::RegisterDef *def = registerDefs.lookup(name);
  if (!def || failedNames.contains(name))
    return {};
  mlir::Location loc = location(def->annot.loc);
  Type type = lowerType(def->type, {});
  if (!type) {
    emitError(loc) << "cannot lower the type of register " << name << " ("
                   << unlowered << ")";
    failedNames.insert(name);
    ++failures;
    return {};
  }
  // A register is state that every instruction takes as an input, so its
  // initial value is an unspecified value of its type. Registers come after
  // the configuration, since their shapes may depend on it.
  OpBuilder::InsertionGuard guard(builder);
  builder.setInsertionPointToEnd(module.getBody());
  auto op = var::GlobalOp::create(
      builder, loc, uniqueSymbol(name), StringAttr(),
      var::GlobalKindAttr::get(ctx, var::GlobalKind::var), TypeAttr::get(type));
  registers[name] = op;
  Region &region = op.getInitializer();
  region.push_back(new Block());
  TypeSubst subst;
  BodyImporter body(*this, region, loc, subst);
  body.b.setInsertionPointToEnd(&region.front());
  var::YieldOp::create(body.b, loc, body.unspecified(def->type, type));
  return op;
}

func::FuncOp ModuleImporter::getLet(StringRef name) {
  if (func::FuncOp existing = lets.lookup(name))
    return existing;
  const sail::LetDef *def = letDefs.lookup(name);
  if (!def || failedNames.contains(name))
    return {};
  mlir::Location loc = location(def->annot.loc);
  Type type = lowerType(def->exp->annot.type, {});
  if (!type) {
    emitError(loc) << "cannot lower the type of " << name << " (" << unlowered
                   << ")";
    failedNames.insert(name);
    ++failures;
    return {};
  }
  OpBuilder::InsertionGuard guard(builder);
  builder.setInsertionPointToEnd(module.getBody());
  auto op =
      func::FuncOp::create(builder, loc, uniqueSymbol(("let." + name).str()),
                           FunctionType::get(ctx, {}, {type}));
  lets[name] = op;
  Block *entry = op.addEntryBlock();
  TypeSubst subst;
  BodyImporter body(*this, op.getBody(), loc, subst);
  body.b.setInsertionPointToEnd(entry);
  body.resultType = type;
  Value value = body.exp(def->exp);
  if (!body.terminated()) {
    if (value.getType() != type)
      body.fail("value does not match the type of " + name);
    else
      func::ReturnOp::create(body.b, body.loc, value);
  }
  if (body.failed || body.partial)
    ++failures;
  if (body.failed) {
    op.getBody().dropAllReferences();
    op.getBody().getBlocks().clear();
    op.setPrivate();
  }
  return op;
}

func::FuncOp ModuleImporter::configAccessor(ArrayRef<StringRef> path, Type type,
                                            mlir::Location loc) {
  std::string key = llvm::join(path, ".");
  auto [it, inserted] = configFields.insert({key, type});
  if (!inserted && it->second != type) {
    emitError(loc) << "configuration key " << key
                   << " is read with different types";
    return {};
  }
  if (func::FuncOp existing = configAccessors.lookup(key))
    return existing;
  OpBuilder::InsertionGuard guard(builder);
  builder.setInsertionPointToEnd(module.getBody());
  auto op = func::FuncOp::create(builder, loc, uniqueSymbol("config." + key),
                                 FunctionType::get(ctx, {}, {type}));
  configAccessors[key] = op;
  return op;
}

/// Calls a function on each expression directly inside an expression, and
/// another on each identifier it assigns to.
static void
visitChildren(const sail::Exp *e,
              llvm::function_ref<void(const sail::Exp *)> onExp,
              llvm::function_ref<void(const sail::Id &)> onAssigned) {
  using K = sail::Exp::Kind;
  auto lexp = [&](const sail::LExp *l, auto &self) -> void {
    switch (l->kind) {
    case sail::LExp::Kind::Deref:
      onExp(cast<sail::DerefLExp>(l)->exp);
      return;
    case sail::LExp::Kind::Tuple:
    case sail::LExp::Kind::VectorConcat:
      for (const sail::LExp *element : cast<sail::ListLExp>(l)->elements)
        self(element, self);
      return;
    case sail::LExp::Kind::Vector:
      self(cast<sail::VectorLExp>(l)->lexp, self);
      onExp(cast<sail::VectorLExp>(l)->index);
      return;
    case sail::LExp::Kind::VectorRange: {
      auto *r = cast<sail::VectorRangeLExp>(l);
      self(r->lexp, self);
      onExp(r->high);
      onExp(r->low);
      return;
    }
    case sail::LExp::Kind::Field:
      self(cast<sail::FieldLExp>(l)->lexp, self);
      return;
    case sail::LExp::Kind::Id:
      onAssigned(cast<sail::IdLExp>(l)->id);
      return;
    case sail::LExp::Kind::Typ:
      onAssigned(cast<sail::TypLExp>(l)->id);
      return;
    }
  };
  switch (e->kind) {
  case K::Config:
    return;
  case K::Block:
  case K::Tuple:
  case K::Vector:
  case K::List:
    for (const sail::Exp *element : cast<sail::ListExp>(e)->elements)
      onExp(element);
    return;
  case K::Typ:
    onExp(cast<sail::TypExp>(e)->exp);
    return;
  case K::App:
    for (const sail::Exp *arg : cast<sail::AppExp>(e)->args)
      onExp(arg);
    return;
  case K::If: {
    auto *i = cast<sail::IfExp>(e);
    onExp(i->cond);
    onExp(i->thenExp);
    onExp(i->elseExp);
    return;
  }
  case K::Loop: {
    auto *l = cast<sail::LoopExp>(e);
    onExp(l->measure);
    onExp(l->cond);
    onExp(l->body);
    return;
  }
  case K::For: {
    auto *f = cast<sail::ForExp>(e);
    onExp(f->from);
    onExp(f->to);
    onExp(f->step);
    onExp(f->body);
    return;
  }
  case K::VectorAppend:
  case K::Cons:
  case K::Assert:
    onExp(cast<sail::BinaryExp>(e)->lhs);
    onExp(cast<sail::BinaryExp>(e)->rhs);
    return;
  case K::Struct:
    for (const sail::FExp *f : cast<sail::StructExp>(e)->fields)
      onExp(f->value);
    return;
  case K::StructUpdate:
    onExp(cast<sail::StructUpdateExp>(e)->exp);
    for (const sail::FExp *f : cast<sail::StructUpdateExp>(e)->fields)
      onExp(f->value);
    return;
  case K::Field:
    onExp(cast<sail::FieldExp>(e)->exp);
    return;
  case K::Match:
  case K::Try:
    onExp(cast<sail::MatchExp>(e)->exp);
    for (const sail::PExp *arm : cast<sail::MatchExp>(e)->arms) {
      onExp(arm->guard);
      onExp(arm->body);
    }
    return;
  case K::Let:
  case K::InternalPlet:
    onExp(cast<sail::LetExp>(e)->value);
    onExp(cast<sail::LetExp>(e)->body);
    return;
  case K::Assign:
    lexp(cast<sail::AssignExp>(e)->lexp, lexp);
    onExp(cast<sail::AssignExp>(e)->value);
    return;
  case K::Var:
    lexp(cast<sail::VarExp>(e)->lexp, lexp);
    onExp(cast<sail::VarExp>(e)->value);
    onExp(cast<sail::VarExp>(e)->body);
    return;
  case K::Return:
  case K::Exit:
  case K::Throw:
  case K::InternalReturn:
    onExp(cast<sail::UnaryExp>(e)->exp);
    return;
  case K::InternalAssume:
    onExp(cast<sail::InternalAssumeExp>(e)->exp);
    return;
  case K::Id:
  case K::Lit:
  case K::Sizeof:
  case K::Ref:
  case K::Undef:
  case K::InternalValue:
  case K::Constraint:
    return;
  }
}

/// Adds the keys of the configuration reads in an expression to the fields of
/// the configuration, unless their types cannot be lowered.
void ModuleImporter::collectConfig(const sail::Exp *e) {
  if (!e)
    return;
  if (auto *c = dyn_cast<sail::ConfigExp>(e)) {
    if (Type type = lowerType(e->annot.type, {}))
      configFields.insert({llvm::join(c->key, "."), type});
    return;
  }
  visitChildren(
      e, [&](const sail::Exp *child) { collectConfig(child); },
      [](const sail::Id &) {});
}

/// Returns whether an expression imports without referring to a register
/// whose type cannot be lowered outside an expression that can trap: it
/// refers to none, its type lowers, or all of its children import.
bool ModuleImporter::importable(const sail::Exp *e, const TypeSubst &subst) {
  if (!e || unlowerableRegister(e).empty() || lowerType(e->annot.type, subst))
    return true;
  if (isa<sail::IdExp>(e))
    return false;
  bool all = true;
  visitChildren(
      e, [&](const sail::Exp *child) { all = all && importable(child, subst); },
      [&](const sail::Id &id) { all = all && !unlowerableRegisterId(id); });
  return all;
}

/// Returns whether an identifier names a register whose type cannot be
/// lowered.
bool ModuleImporter::unlowerableRegisterId(const sail::Id &id) {
  const sail::RegisterDef *def = registerDefs.lookup(idName(id));
  return def && !lowerType(def->type, {});
}

/// Returns a register whose type cannot be lowered that an expression reads
/// or assigns, or an empty name.
StringRef ModuleImporter::unlowerableRegister(const sail::Exp *e) {
  if (!e)
    return {};
  auto it = unlowerableRefs.find(e);
  if (it != unlowerableRefs.end())
    return it->second;
  auto unlowerable = [&](const sail::Id &id) -> StringRef {
    return unlowerableRegisterId(id) ? id.name : StringRef();
  };
  StringRef found;
  if (auto *i = dyn_cast<sail::IdExp>(e))
    found = unlowerable(i->id);
  else
    visitChildren(
        e,
        [&](const sail::Exp *child) {
          if (found.empty())
            found = unlowerableRegister(child);
        },
        [&](const sail::Id &id) {
          if (found.empty())
            found = unlowerable(id);
        });
  unlowerableRefs[e] = found;
  return found;
}

/// Creates the configuration global and the bodies of its accessors. The
/// keys form a tree, and the global is a structure with a field for each
/// first component of a key, nested along the remaining components.
void ModuleImporter::finishConfig() {
  if (configFields.empty())
    return;
  struct Node {
    std::map<std::string, Node> children;
    Type type;
  };
  Node root;
  for (auto &[key, type] : configFields) {
    Node *node = &root;
    SmallVector<StringRef> parts;
    StringRef(key).split(parts, '.');
    for (StringRef part : parts)
      node = &node->children[part.str()];
    node->type = type;
  }
  std::function<Type(const Node &)> build = [&](const Node &node) -> Type {
    if (node.children.empty())
      return node.type;
    SmallVector<hw::StructType::FieldInfo> fields;
    for (auto &[name, child] : node.children) {
      Type t = build(child);
      if (!t)
        return {};
      fields.push_back({StringAttr::get(ctx, name), t});
    }
    return hw::StructType::get(ctx, fields);
  };
  Type type = build(root);
  mlir::Location loc = UnknownLoc::get(ctx);
  if (!type || !symbols.insert("config").second) {
    emitError(loc) << "cannot create the configuration global";
    ++failures;
    return;
  }
  OpBuilder::InsertionGuard guard(builder);
  builder.setInsertionPointToStart(module.getBody());
  auto global = var::GlobalOp::create(
      builder, loc, StringAttr::get(ctx, "config"), StringAttr(),
      var::GlobalKindAttr::get(ctx, var::GlobalKind::var), TypeAttr::get(type));
  // The initial value is a structure of unspecified leaves, so that each key
  // is a separate input unless the configuration pins it.
  global.getInitializer().push_back(new Block());
  OpBuilder init = OpBuilder::atBlockEnd(&global.getInitializer().front());
  std::function<Value(Type)> leaves = [&](Type t) -> Value {
    auto structType = dyn_cast<hw::StructType>(t);
    if (!structType)
      return ub::PoisonOp::create(init, loc, t);
    SmallVector<Value> fields;
    for (const hw::StructType::FieldInfo &f : structType.getElements())
      fields.push_back(leaves(f.type));
    return hw::StructCreateOp::create(init, loc, structType, fields);
  };
  var::YieldOp::create(init, loc, leaves(type));
  for (auto &[key, type] : configFields) {
    func::FuncOp op = configAccessors.lookup(key);
    if (!op)
      continue;
    OpBuilder b = OpBuilder::atBlockEnd(op.addEntryBlock());
    Value ref = var::GlobalRefOp::create(
        b, loc, var::RefType::get(ctx, global.getType()),
        FlatSymbolRefAttr::get(global.getSymNameAttr()));
    Value value = var::LoadOp::create(b, loc, ref);
    SmallVector<StringRef> parts;
    StringRef(key).split(parts, '.');
    for (StringRef part : parts)
      value = hw::StructExtractOp::create(b, loc, value, part);
    func::ReturnOp::create(b, loc, value);
  }
}

ISA::ExceptionTypeOp ModuleImporter::exceptionType(mlir::Location loc) {
  if (exception)
    return exception;
  Type payload = namedType("exception", {}, {}, 0);
  if (!payload)
    return {};
  OpBuilder::InsertionGuard guard(builder);
  builder.setInsertionPointToStart(module.getBody());
  exception =
      ISA::ExceptionTypeOp::create(builder, loc, uniqueSymbol("exception"),
                                   StringAttr(), TypeAttr::get(payload));
  return exception;
}

void ModuleImporter::importFunction(PendingBody &p) {
  func::FuncOp op = p.op;
  Block *entry = op.addEntryBlock();
  BodyImporter body(*this, op.getBody(), op.getLoc(), p.subst);
  body.b.setInsertionPointToEnd(entry);
  body.resultType = op.getResultTypes().front();
  const sail::Type *fnType = p.spec->scheme.type;
  for (auto [arg, type] : llvm::zip(entry->getArguments(), fnType->types))
    body.bindKids(type, arg);
  if (p.def->clauses.size() != 1) {
    body.fail("function with more than one clause");
  } else {
    const sail::PExp *pexp = p.def->clauses.front()->pexp;
    const sail::Pat *pat = pexp->pat;
    while (auto *t = dyn_cast<sail::TypPatNode>(pat))
      pat = t->pat;
    auto *tuple = dyn_cast<sail::ListPat>(pat);
    unsigned n = entry->getNumArguments();
    if (n == 1) {
      body.bindIrrefutable(pexp->pat, entry->getArgument(0));
    } else if (tuple && tuple->kind == sail::Pat::Kind::Tuple &&
               tuple->elements.size() == n) {
      for (auto [element, arg] :
           llvm::zip(tuple->elements, entry->getArguments()))
        body.bindIrrefutable(element, arg);
    } else {
      // A function with merged clauses binds the tuple of its arguments.
      body.bindIrrefutable(
          pexp->pat, body.tuple(SmallVector<Value>(entry->getArguments())));
    }
    if (pexp->guard && !body.failed)
      body.fail("function clause with a guard");
    if (!body.failed) {
      Value result = body.exp(pexp->body);
      if (!body.terminated()) {
        if (result.getType() != body.resultType)
          body.fail("result does not match the type of the function");
        else
          func::ReturnOp::create(body.b, body.loc, result);
      }
    }
  }
  if (!body.failed) {
    if (body.partial)
      ++failures;
    return;
  }
  ++failures;
  op.getBody().dropAllReferences();
  op.getBody().getBlocks().clear();
  op.setPrivate();
}

/// Names the arguments of a root of one clause after the patterns of the
/// clause, and gives it a function that returns an unspecified value of each
/// argument with the shape its type gives it, which the root names in
/// isa.arguments. A root whose shapes cannot be evaluated gets no function.
void ModuleImporter::importArguments(StringRef name) {
  func::FuncOp op = funcs.lookup(name);
  const sail::ValSpec *spec = valSpecs.lookup(name);
  const sail::FunDef *def = funDefs.lookup(name);
  if (!op || !spec || !def || def->clauses.size() != 1 ||
      op.getNumArguments() == 0)
    return;
  auto unit = dyn_cast<hw::StructType>(op.getArgumentTypes().front());
  if (op.getNumArguments() == 1 && unit && unit.getElements().empty())
    return;
  // The name of an argument is the identifier its pattern binds, unless Sail
  // generated the identifier, as it does when it merges clauses.
  auto written = [&](const sail::Id &id) -> std::string {
    std::string name = idName(id);
    return StringRef(name).contains('#') ? "" : name;
  };
  std::function<std::string(const sail::Pat *)> nameOf =
      [&](const sail::Pat *pat) -> std::string {
    if (auto *id = dyn_cast<sail::IdPat>(pat))
      return written(id->id);
    if (auto *as = dyn_cast<sail::AsPat>(pat))
      return written(as->id);
    if (auto *typ = dyn_cast<sail::TypPatNode>(pat))
      return nameOf(typ->pat);
    if (auto *var = dyn_cast<sail::VarPat>(pat))
      return nameOf(var->pat);
    return "";
  };
  const sail::Pat *pat = def->clauses.front()->pexp->pat;
  while (auto *t = dyn_cast<sail::TypPatNode>(pat))
    pat = t->pat;
  unsigned n = op.getNumArguments();
  SmallVector<std::string> names;
  auto *tuple = dyn_cast<sail::ListPat>(pat);
  if (n == 1)
    names.push_back(nameOf(pat));
  else if (tuple && tuple->kind == sail::Pat::Kind::Tuple &&
           tuple->elements.size() == n)
    for (const sail::Pat *element : tuple->elements)
      names.push_back(nameOf(element));
  else
    names.resize(n);
  // An argument without a name of its own, or whose name an earlier argument
  // has, is named argN, with a suffix when another argument has that name.
  llvm::StringSet<> used;
  SmallVector<unsigned> unnamed;
  for (auto [i, argName] : llvm::enumerate(names))
    if (argName.empty() || !used.insert(argName).second)
      unnamed.push_back(i);
  for (unsigned i : unnamed) {
    std::string candidate = "arg" + std::to_string(i);
    for (unsigned k = 1; used.contains(candidate); ++k)
      candidate = "arg" + std::to_string(i) + "_" + std::to_string(k);
    used.insert(candidate);
    names[i] = candidate;
  }
  for (auto [i, argName] : llvm::enumerate(names))
    op.setArgAttr(i, "isa.name", StringAttr::get(ctx, argName));

  OpBuilder::InsertionGuard guard(builder);
  builder.setInsertionPointToEnd(module.getBody());
  mlir::Location loc = op.getLoc();
  auto shapes = func::FuncOp::create(
      builder, loc, uniqueSymbol((name + ".arguments").str()),
      FunctionType::get(ctx, {}, op.getArgumentTypes()));
  shapes.setPrivate();
  BodyImporter body(*this, shapes.getBody(), loc, {});
  body.b.setInsertionPointToEnd(shapes.addEntryBlock());
  SmallVector<Value> values;
  for (auto [t, type] :
       llvm::zip(spec->scheme.type->types, op.getArgumentTypes())) {
    Value v = body.unspecified(t, type);
    if (v.getDefiningOp<ub::PoisonOp>())
      body.failed = true;
    values.push_back(v);
  }
  if (body.failed) {
    shapes.erase();
    return;
  }
  func::ReturnOp::create(body.b, loc, values);
  op->setAttr("isa.arguments", FlatSymbolRefAttr::get(shapes.getSymNameAttr()));
}

sail::ImportResult ModuleImporter::run() {
  module = ModuleOp::create(UnknownLoc::get(ctx));
  ISA::setStage(module, ISA::Stage::Dynamic);
  // The backends treat the roots of a Sail specification, which write the PC
  // themselves, apart from those of the Arm pseudocode.
  module->setAttr("isa.frontend", StringAttr::get(ctx, "sail"));
  builder.setInsertionPointToEnd(module.getBody());
  indexDefs();
  mlir::Location loc = UnknownLoc::get(ctx);
  if (options.roots.empty() && options.registers.empty()) {
    for (auto &entry : funDefs) {
      const sail::ValSpec *spec = valSpecs.lookup(entry.getKey());
      if (!spec ||
          llvm::any_of(spec->scheme.quant, [](const sail::QuantItem &q) {
            return !q.isConstraint && q.var.kind == sail::VarKind::Type;
          }))
        continue;
      getFunction(entry.getKey(), {}, loc);
    }
  } else {
    for (const std::string &root : options.roots)
      getFunction(root, {}, loc);
    for (const std::string &name : options.registers)
      getRegister(name);
  }
  while (!pending.empty()) {
    PendingBody p = std::move(pending.back());
    pending.pop_back();
    importFunction(p);
  }
  for (const std::string &root : options.roots)
    importArguments(root);
  // Every configuration key and every abstract type is a field, whether or
  // not the imported functions read it, so that the paths a configuration
  // pins do not depend on its roots.
  for (const sail::Def *d : program.getDefs()) {
    if (auto *f = dyn_cast<sail::FunDefDef>(d))
      for (const sail::Funcl *c : f->funDef->clauses)
        collectConfig(c->pexp->body);
    else if (auto *l = dyn_cast<sail::LetDef>(d))
      collectConfig(l->exp);
    else if (auto *r = dyn_cast<sail::RegisterDef>(d); r && r->init)
      collectConfig(r->init);
  }
  for (auto &entry : typeDefs) {
    const sail::TypeDef *td = entry.getValue();
    if (td->kind != sail::TypeDef::Kind::Abstract || !td->hasConfigKey)
      continue;
    Type type = td->abstractKind == sail::VarKind::Bool
                    ? Type(IntegerType::get(ctx, 1))
                    : Type(ap::IntType::get(ctx));
    configFields.insert({llvm::join(td->configKey, "."), type});
  }
  finishConfig();
  sail::ImportResult result;
  result.module = module;
  result.failures = failures;
  return result;
}

sail::ImportResult sail::importProgram(const Program &program,
                                       MLIRContext &context,
                                       const ImportOptions &options) {
  return ModuleImporter(program, context, options).run();
}

//===----------------------------------------------------------------------===//
// BodyImporter: helpers
//===----------------------------------------------------------------------===//

BodyImporter::BodyImporter(ModuleImporter &module, Region &region,
                           mlir::Location loc, const TypeSubst &subst)
    : m(module), ctx(module.ctx), b(module.ctx), region(region), loc(loc),
      subst(subst) {}

BodyImporter::LocGuard::LocGuard(BodyImporter &body, const sail::Location &l)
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

/// Ends the current block with a trap where the body refers to a definition
/// that could not be imported, and continues in an unreachable block, so that
/// the rest of the body is imported. Without the type of the reference, the
/// body fails instead.
Value BodyImporter::unsupported(const Twine &message, Type type) {
  if (!type)
    return fail(message);
  if (!failed && !partial)
    emitError(loc) << message;
  partial = true;
  if (!terminated())
    ISA::UnreachableOp::create(b, loc, ("unsupported: " + message).str(),
                               ISA::ErrorCode::UNR);
  ensureOpen();
  return ub::PoisonOp::create(b, loc, type);
}

Type BodyImporter::lower(const sail::Type *t) { return m.lowerType(t, subst); }

Value BodyImporter::intConst(const APInt &value) {
  return ap::IntConstantOp::create(b, loc, ap::IntAttr::get(ctx, value));
}

Value BodyImporter::integer(const sail::Integer &value) {
  if (!value.isBig())
    return intConst(value.value);
  return intConst(APInt(value.big.size() * 4 + 2, value.big, 10));
}

Value BodyImporter::boolConst(bool value) {
  return arith::ConstantOp::create(b, loc, b.getBoolAttr(value));
}

Value BodyImporter::unit() {
  return hw::StructCreateOp::create(b, loc, m.unitType(), ValueRange{});
}

/// Returns poison of a type, created once at the start of the body so that
/// it dominates every use.
Value BodyImporter::poison(Type type) {
  auto it = poisons.find(type);
  if (it != poisons.end())
    return it->second;
  OpBuilder::InsertionGuard guard(b);
  b.setInsertionPointToStart(&region.front());
  Value value = ub::PoisonOp::create(b, loc, type);
  poisons[type] = value;
  return value;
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

Value BodyImporter::select(Value cond, Value lhs, Value rhs) {
  return arith::SelectOp::create(b, loc, cond, lhs, rhs);
}

/// Compares two values of the same type for equality.
Value BodyImporter::equal(Value lhs, Value rhs) {
  Type type = lhs.getType();
  if (type != rhs.getType())
    return fail("comparison of values of different types", b.getI1Type());
  if (isa<ap::IntType>(type))
    return icmp(Predicate::eq, lhs, rhs);
  if (isa<ap::BitsType>(type))
    return ap::BitsCmpOp::create(b, loc, Predicate::eq, lhs, rhs);
  if (isa<ap::RealType>(type))
    return ap::RealCmpOp::create(b, loc, Predicate::eq, lhs, rhs);
  if (type.isInteger(1))
    return arith::CmpIOp::create(b, loc, arith::CmpIPredicate::eq, lhs, rhs);
  if (isa<ISA::StringType>(type))
    return ISA::StringEqOp::create(b, loc, lhs, rhs);
  if (isa<ISA::EnumType>(type))
    return ISA::EnumEqOp::create(b, loc, lhs, rhs);
  if (auto structType = dyn_cast<hw::StructType>(type)) {
    if (m.unionTypes.contains(type))
      return equalUnions(lhs, rhs);
    Value result = boolConst(true);
    for (const hw::StructType::FieldInfo &f : structType.getElements())
      result = andi(result, equal(field(lhs, f.name), field(rhs, f.name)));
    return result;
  }
  return fail("comparison of values of an unsupported type", b.getI1Type());
}

/// Compares two unions: their tags, and the payloads of the constructor of
/// the tags when they are equal. A payload is compared only for its
/// constructor, since the payloads of the other constructors are poison.
Value BodyImporter::equalUnions(Value lhs, Value rhs) {
  auto structType = cast<hw::StructType>(lhs.getType());
  auto enumType = cast<ISA::EnumType>(structType.getFieldType("tag"));
  Value lhsTag = field(lhs, "tag");
  Value rhsTag = field(rhs, "tag");
  Block *joinBlock = newBlock();
  joinBlock->addArgument(b.getI1Type(), loc);
  Block *payloads = newBlock();
  cf::CondBranchOp::create(
      b, loc, ISA::EnumEqOp::create(b, loc, lhsTag, rhsTag), payloads,
      ValueRange{}, joinBlock, ValueRange{boolConst(false)});
  b.setInsertionPointToEnd(payloads);
  for (Attribute label : enumType.getLabels()) {
    StringRef ctor = cast<StringAttr>(label).getValue();
    Block *match = newBlock();
    Block *next = newBlock();
    Value labelValue =
        ISA::EnumConstantOp::create(b, loc, enumType, cast<StringAttr>(label));
    cf::CondBranchOp::create(
        b, loc, ISA::EnumEqOp::create(b, loc, lhsTag, labelValue), match, next);
    b.setInsertionPointToEnd(match);
    Value eq = equal(field(lhs, ctor), field(rhs, ctor));
    cf::BranchOp::create(b, loc, joinBlock, eq);
    b.setInsertionPointToEnd(next);
  }
  ISA::UnreachableOp::create(b, loc, "unknown constructor",
                             ISA::ErrorCode::UNR);
  continueAt(joinBlock);
  return joinBlock->getArgument(0);
}

Value BodyImporter::tuple(ArrayRef<Value> elements) {
  SmallVector<hw::StructType::FieldInfo> fields;
  for (auto [i, v] : llvm::enumerate(elements))
    fields.push_back({StringAttr::get(ctx, Twine(i)), v.getType()});
  return hw::StructCreateOp::create(b, loc, hw::StructType::get(ctx, fields),
                                    elements);
}

Value BodyImporter::field(Value record, StringRef name) {
  auto structType = dyn_cast<hw::StructType>(record.getType());
  if (!structType || !structType.getFieldIndex(name))
    return fail("no field " + name);
  return hw::StructExtractOp::create(b, loc, record, name);
}

void BodyImporter::check(Value condition, StringRef message) {
  ISA::AssertOp::create(b, loc, condition, message, ISA::ErrorCode::DAF);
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

/// Starts a new block when the current one has ended, so that expressions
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

/// Continues in a new block when the condition holds, and branches to the
/// failure block otherwise.
void BodyImporter::test(Value cond, Block *failure) {
  if (matchPattern(cond, m_One()))
    return;
  Block *next = newBlock();
  cf::CondBranchOp::create(b, loc, cond, next, failure);
  b.setInsertionPointToEnd(next);
}

/// Branches with a value to a join block, unless the current block has
/// ended, and checks the type of the value against the block argument.
Value BodyImporter::join(Block *block, Value v) {
  if (terminated())
    return v;
  if (v.getType() != block->getArgument(0).getType())
    return fail("branch value does not match the type of the expression");
  cf::BranchOp::create(b, loc, block, v);
  return v;
}

//===----------------------------------------------------------------------===//
// BodyImporter: type-level values
//===----------------------------------------------------------------------===//

/// Binds the integer and boolean type variables of an argument type to the
/// value of the argument, or to its width for a bitvector.
void BodyImporter::bindKids(const sail::Type *type, Value v) {
  if (type->kind != sail::Type::Kind::App || type->args.size() != 1)
    return;
  const sail::TypeArg *arg = type->args[0];
  std::string name = idName(type->id);
  if (name == "atom_bool" && arg->kind == sail::TypeArg::Kind::Bool &&
      arg->constraint->kind == sail::Constraint::Kind::Var &&
      v.getType().isInteger(1)) {
    kids.insert(arg->constraint->kid, v);
    return;
  }
  if (arg->kind != sail::TypeArg::Kind::Nexp ||
      arg->nexp->kind != sail::Nexp::Kind::Var)
    return;
  StringRef kid = arg->nexp->kid;
  if ((name == "atom" || name == "implicit" || name == "itself") &&
      isa<ap::IntType>(v.getType()))
    kids.insert(kid, v);
  else if ((name == "bitvector" || name == "bits") &&
           isa<ap::BitsType>(v.getType()))
    kids.insert(kid, ap::BitsWidthOp::create(b, loc, v));
}

Value BodyImporter::typeArgNexp(const sail::TypeArg *arg, bool quiet) {
  if (arg->kind != sail::TypeArg::Kind::Nexp)
    return quiet ? Value() : fail("type argument is not a number");
  return nexp(arg->nexp, quiet);
}

/// Evaluates a numeric type expression. When quiet, a missing value yields
/// null instead of a failure.
Value BodyImporter::nexp(const sail::Nexp *n, bool quiet) {
  auto missing = [&](const Twine &message) -> Value {
    return quiet ? Value() : fail(message);
  };
  switch (n->kind) {
  case sail::Nexp::Kind::Constant:
    return integer(n->constant);
  case sail::Nexp::Kind::Var: {
    Value v = kids.lookup(n->kid);
    return v ? v : missing("no value for the type variable " + n->kid);
  }
  case sail::Nexp::Kind::Id: {
    std::string name = idName(n->id);
    const sail::TypeDef *td = m.typeDef(name);
    if (td && td->kind == sail::TypeDef::Kind::Abstract && td->hasConfigKey) {
      func::FuncOp accessor = m.configAccessor(td->configKey, intType(), loc);
      if (!accessor)
        return missing("cannot read the configuration of " + name);
      return call(accessor, {});
    }
    if (td && td->kind == sail::TypeDef::Kind::Abbrev &&
        td->abbrev->kind == sail::TypeArg::Kind::Nexp)
      return nexp(td->abbrev->nexp, quiet);
    return missing("no value for the type " + name);
  }
  case sail::Nexp::Kind::App: {
    std::string name = idName(n->id);
    SmallVector<Value> args;
    for (const sail::Nexp *arg : n->args) {
      Value v = nexp(arg, quiet);
      if (!v)
        return {};
      args.push_back(v);
    }
    if (name == "div" && args.size() == 2)
      return ap::IntFDivOp::create(b, loc, args[0], args[1]);
    if (name == "mod" && args.size() == 2)
      return ap::IntModOp::create(b, loc, args[0], args[1]);
    if (name == "abs" && args.size() == 1)
      return ap::IntAbsOp::create(b, loc, args[0]);
    return missing("unsupported type-level function " + name);
  }
  case sail::Nexp::Kind::If: {
    Value cond = constraint(n->cond, quiet);
    Value lhs = cond ? nexp(n->lhs, quiet) : Value();
    Value rhs = lhs ? nexp(n->rhs, quiet) : Value();
    return rhs ? select(cond, lhs, rhs) : Value();
  }
  case sail::Nexp::Kind::Times:
  case sail::Nexp::Kind::Sum:
  case sail::Nexp::Kind::Minus: {
    Value lhs = nexp(n->lhs, quiet);
    Value rhs = lhs ? nexp(n->rhs, quiet) : Value();
    if (!rhs)
      return {};
    if (n->kind == sail::Nexp::Kind::Times)
      return ap::IntMulOp::create(b, loc, lhs, rhs);
    if (n->kind == sail::Nexp::Kind::Sum)
      return ap::IntAddOp::create(b, loc, lhs, rhs);
    return ap::IntSubOp::create(b, loc, lhs, rhs);
  }
  case sail::Nexp::Kind::Exp: {
    Value v = nexp(n->lhs, quiet);
    return v ? ap::IntPowOp::create(b, loc, intConst(2), v).getResult()
             : Value();
  }
  case sail::Nexp::Kind::Neg: {
    Value v = nexp(n->lhs, quiet);
    return v ? ap::IntNegOp::create(b, loc, v).getResult() : Value();
  }
  }
  return {};
}

/// Evaluates a constraint to a boolean.
Value BodyImporter::constraint(const sail::Constraint *c, bool quiet) {
  auto missing = [&](const Twine &message) -> Value {
    return quiet ? Value() : fail(message, b.getI1Type());
  };
  using K = sail::Constraint::Kind;
  switch (c->kind) {
  case K::True:
    return boolConst(true);
  case K::False:
    return boolConst(false);
  case K::Equal:
  case K::NotEqual: {
    if (c->lhsArg->kind == sail::TypeArg::Kind::Bool &&
        c->rhsArg->kind == sail::TypeArg::Kind::Bool) {
      Value lhs = constraint(c->lhsArg->constraint, quiet);
      Value rhs = lhs ? constraint(c->rhsArg->constraint, quiet) : Value();
      if (!rhs)
        return {};
      return arith::CmpIOp::create(b, loc,
                                   c->kind == K::Equal
                                       ? arith::CmpIPredicate::eq
                                       : arith::CmpIPredicate::ne,
                                   lhs, rhs);
    }
    Value lhs = typeArgNexp(c->lhsArg, quiet);
    Value rhs = lhs ? typeArgNexp(c->rhsArg, quiet) : Value();
    if (!rhs)
      return {};
    return icmp(c->kind == K::Equal ? Predicate::eq : Predicate::ne, lhs, rhs);
  }
  case K::Ge:
  case K::Gt:
  case K::Le:
  case K::Lt: {
    Value lhs = nexp(c->lhsNexp, quiet);
    Value rhs = lhs ? nexp(c->rhsNexp, quiet) : Value();
    if (!rhs)
      return {};
    Predicate p = c->kind == K::Ge   ? Predicate::ge
                  : c->kind == K::Gt ? Predicate::gt
                  : c->kind == K::Le ? Predicate::le
                                     : Predicate::lt;
    return icmp(p, lhs, rhs);
  }
  case K::Set: {
    Value v = nexp(c->lhsNexp, quiet);
    if (!v)
      return {};
    Value result = boolConst(false);
    for (const sail::Integer &value : c->set)
      result = ori(result, icmp(Predicate::eq, v, integer(value)));
    return result;
  }
  case K::And:
  case K::Or: {
    Value lhs = constraint(c->lhs, quiet);
    Value rhs = lhs ? constraint(c->rhs, quiet) : Value();
    if (!rhs)
      return {};
    return c->kind == K::And ? andi(lhs, rhs) : ori(lhs, rhs);
  }
  case K::App: {
    std::string name = idName(c->id);
    if (name == "not" && c->args.size() == 1 &&
        c->args[0]->kind == sail::TypeArg::Kind::Bool) {
      Value v = constraint(c->args[0]->constraint, quiet);
      return v ? noti(v) : Value();
    }
    return missing("unsupported type-level predicate " + name);
  }
  case K::Id: {
    std::string name = idName(c->id);
    const sail::TypeDef *td = m.typeDef(name);
    if (td && td->kind == sail::TypeDef::Kind::Abstract && td->hasConfigKey) {
      func::FuncOp accessor =
          m.configAccessor(td->configKey, b.getI1Type(), loc);
      if (!accessor)
        return missing("cannot read the configuration of " + name);
      return call(accessor, {});
    }
    if (td && td->kind == sail::TypeDef::Kind::Abbrev &&
        td->abbrev->kind == sail::TypeArg::Kind::Bool)
      return constraint(td->abbrev->constraint, quiet);
    return missing("no value for the constraint " + name);
  }
  case K::Var: {
    Value v = kids.lookup(c->kid);
    return v ? v : missing("no value for the type variable " + c->kid);
  }
  }
  return {};
}

/// Returns an unspecified value of a type with the shape the Sail type gives
/// it, or poison when the shape cannot be evaluated.
Value BodyImporter::unspecified(const sail::Type *t, Type type) {
  SmallVector<Value> shape;
  SmallVector<int64_t> ranges;
  TypeArgShapes typeArgs;
  {
    KidScope scope(kids);
    if (!shapeOf(t, typeArgs, shape, ranges))
      return ub::PoisonOp::create(b, loc, type);
  }
  return arbitrary(type, shape, ranges);
}

/// Evaluates the shape of a type as isa.arbitrary takes it, in a pre-order
/// traversal: the width of each bitvector, the length of each vector before
/// the shape of its elements, and the bounds of each integer. Returns false
/// when a part of the shape has no value.
bool BodyImporter::shapeOf(const sail::Type *t, const TypeArgShapes &typeArgs,
                           SmallVectorImpl<Value> &shape,
                           SmallVectorImpl<int64_t> &ranges, unsigned depth) {
  if (!t || depth > 64)
    return false;
  auto number = [&](const sail::TypeArg *arg) -> Value {
    return typeArgNexp(arg, true);
  };
  switch (t->kind) {
  case sail::Type::Kind::Exist:
    return shapeOf(t->result, typeArgs, shape, ranges, depth + 1);
  case sail::Type::Kind::Var: {
    auto it = typeArgs.find(t->kid);
    if (it == typeArgs.end() || !it->second)
      return false;
    shape.append(it->second->shape);
    ranges.append(it->second->ranges);
    return true;
  }
  case sail::Type::Kind::Tuple:
    for (const sail::Type *element : t->types)
      if (!shapeOf(element, typeArgs, shape, ranges, depth + 1))
        return false;
    return true;
  case sail::Type::Kind::Id:
  case sail::Type::Kind::App:
    break;
  default:
    return false;
  }
  std::string name = idName(t->id);
  ArrayRef<const sail::TypeArg *> args = t->args;
  if (name == "bool" || name == "atom_bool" || name == "unit" ||
      name == "string" || name == "real")
    return true;
  if (name == "int" || name == "nat") {
    ranges.push_back(0);
    return true;
  }
  if (name == "bit") {
    shape.push_back(intConst(1));
    return true;
  }
  if ((name == "atom" || name == "implicit" || name == "itself") &&
      args.size() == 1) {
    Value v = number(args[0]);
    if (!v)
      return false;
    shape.append({v, v});
    ranges.push_back(1);
    return true;
  }
  if (name == "range" && args.size() == 2) {
    Value lo = number(args[0]);
    Value hi = lo ? number(args[1]) : Value();
    if (!hi)
      return false;
    shape.append({lo, hi});
    ranges.push_back(1);
    return true;
  }
  if ((name == "bitvector" || name == "bits") && args.size() == 1) {
    Value width = number(args[0]);
    if (!width)
      return false;
    shape.push_back(width);
    return true;
  }
  if (name == "vector" && args.size() == 2 &&
      args[1]->kind == sail::TypeArg::Kind::Type) {
    Value length = number(args[0]);
    if (!length)
      return false;
    shape.push_back(length);
    return shapeOf(args[1]->type, typeArgs, shape, ranges, depth + 1);
  }
  const sail::TypeDef *td = m.typeDef(name);
  if (!td)
    return false;
  // The parameters of the definition are bound to the arguments, integers
  // and booleans as type variables and types as their shapes. The arguments are
  // evaluated in the scope of the use, before the parameters are bound.
  TypeArgShapes inner;
  SmallVector<std::pair<StringRef, Value>> numbers;
  unsigned index = 0;
  for (const sail::QuantItem &q : td->quant) {
    if (q.isConstraint)
      continue;
    if (index >= args.size())
      return false;
    const sail::TypeArg *arg = args[index++];
    if (q.var.kind == sail::VarKind::Type) {
      if (arg->kind != sail::TypeArg::Kind::Type)
        return false;
      Fragment fragment;
      if (shapeOf(arg->type, typeArgs, fragment.shape, fragment.ranges,
                  depth + 1))
        inner[q.var.kid] = std::move(fragment);
      else
        inner[q.var.kid] = std::nullopt;
    } else {
      Value v = q.var.kind == sail::VarKind::Int ? number(arg)
                : arg->kind == sail::TypeArg::Kind::Bool
                    ? constraint(arg->constraint, true)
                    : Value();
      if (!v)
        return false;
      numbers.push_back({q.var.kid, v});
    }
  }
  KidScope scope(kids);
  for (auto [kid, v] : numbers)
    kids.insert(kid, v);
  switch (td->kind) {
  case sail::TypeDef::Kind::Abbrev:
    return td->abbrev->kind == sail::TypeArg::Kind::Type &&
           shapeOf(td->abbrev->type, inner, shape, ranges, depth + 1);
  case sail::TypeDef::Kind::Record:
    for (const sail::RecordField &f : td->fields)
      if (!shapeOf(f.type, inner, shape, ranges, depth + 1))
        return false;
    return true;
  case sail::TypeDef::Kind::Variant:
    for (const sail::TypeUnion &tu : td->unions)
      if (!shapeOf(tu.type, inner, shape, ranges, depth + 1))
        return false;
    return true;
  case sail::TypeDef::Kind::Enum:
    return true;
  case sail::TypeDef::Kind::Bitfield:
    return shapeOf(td->bitfieldType, inner, shape, ranges, depth + 1);
  case sail::TypeDef::Kind::Abstract:
    return false;
  }
  return false;
}

/// Attaches the facts that a type gives about the result of a function
/// without a body, as far as the type can be evaluated. Every field of a
/// structure is extracted and refined, so that each one carries the facts of
/// its type, and the structure is rebuilt from them. The operands of the facts
/// are evaluated before the operation that defines the value, so that they
/// are known when the result of a cut is typed.
Value BodyImporter::refine(Value v, const sail::Type *t) {
  Operation *saved = factPoint;
  factPoint = v.getDefiningOp();
  Value result = refineWith(v, t, {}, 0);
  factPoint = saved;
  return result;
}

/// Evaluates a numeric type argument of a fact.
Value BodyImporter::factNexp(const sail::TypeArg *arg) {
  OpBuilder::InsertionGuard guard(b);
  if (factPoint)
    b.setInsertionPoint(factPoint);
  // The configuration accessors that a fact calls do not throw, so their
  // calls need no handler, which would end the block.
  Block *saved = handler;
  handler = nullptr;
  Value v = typeArgNexp(arg, true);
  handler = saved;
  return v;
}

Value BodyImporter::refineWith(Value v, const sail::Type *t,
                               const RefineArgs &args, unsigned depth) {
  if (!t || depth > 32)
    return v;
  if (t->kind == sail::Type::Kind::Exist)
    return refineWith(v, t->result, args, depth + 1);
  if (t->kind == sail::Type::Kind::Var) {
    auto it = args.find(t->kid);
    if (it == args.end())
      return v;
    return refineWith(v, it->second.first, *it->second.second, depth + 1);
  }
  auto structType = dyn_cast<hw::StructType>(v.getType());
  auto refineFields = [&](auto typeOf, const RefineArgs &inner) -> Value {
    SmallVector<Value> fields;
    for (auto [i, field] : llvm::enumerate(structType.getElements())) {
      Value f = hw::StructExtractOp::create(b, loc, v, field.name);
      if (const sail::Type *ft = typeOf(i, field.name.getValue()))
        f = refineWith(f, ft, inner, depth + 1);
      fields.push_back(f);
    }
    return hw::StructCreateOp::create(b, loc, structType, fields);
  };
  if (t->kind == sail::Type::Kind::Tuple) {
    if (!structType || structType.getElements().size() != t->types.size())
      return v;
    return refineFields(
        [&](size_t i, StringRef) -> const sail::Type * { return t->types[i]; },
        args);
  }
  if (t->kind != sail::Type::Kind::App && t->kind != sail::Type::Kind::Id)
    return v;
  std::string name = idName(t->id);
  ArrayRef<const sail::TypeArg *> typeArgs =
      t->kind == sail::Type::Kind::App ? t->args
                                       : ArrayRef<const sail::TypeArg *>();
  if ((name == "bitvector" || name == "bits") && typeArgs.size() == 1 &&
      isa<ap::BitsType>(v.getType())) {
    if (Value width = factNexp(typeArgs[0]))
      return ap::BitsAssumeWidthOp::create(b, loc, v, width);
    return v;
  }
  if (name == "atom" && typeArgs.size() == 1 && isa<ap::IntType>(v.getType())) {
    if (Value exact = factNexp(typeArgs[0]))
      return ap::IntAssumeOp::create(b, loc, v, ValueRange{exact, exact});
    return v;
  }
  if (name == "range" && typeArgs.size() == 2 &&
      isa<ap::IntType>(v.getType())) {
    Value lo = factNexp(typeArgs[0]);
    Value hi = lo ? factNexp(typeArgs[1]) : Value();
    if (hi)
      return ap::IntAssumeOp::create(b, loc, v, ValueRange{lo, hi});
    return v;
  }
  const sail::TypeDef *td = m.typeDef(name);
  if (!td)
    return v;
  // The parameters of the definition are bound to the arguments, types to
  // the argument with its scope and integers and booleans as type variables.
  // Integer and boolean parameters are evaluated only when no type parameter
  // could refer to a type variable of the same name.
  RefineArgs inner;
  SmallVector<std::pair<StringRef, Value>> numbers;
  bool typeParams = llvm::any_of(td->quant, [](const sail::QuantItem &q) {
    return !q.isConstraint && q.var.kind == sail::VarKind::Type;
  });
  unsigned index = 0;
  for (const sail::QuantItem &q : td->quant) {
    if (q.isConstraint)
      continue;
    if (index >= typeArgs.size())
      return v;
    const sail::TypeArg *arg = typeArgs[index++];
    if (q.var.kind == sail::VarKind::Type) {
      if (arg->kind != sail::TypeArg::Kind::Type)
        return v;
      inner[q.var.kid] = {arg->type, &args};
    } else {
      if (typeParams)
        return v;
      Value n;
      if (q.var.kind == sail::VarKind::Int) {
        n = factNexp(arg);
      } else if (arg->kind == sail::TypeArg::Kind::Bool) {
        OpBuilder::InsertionGuard guard(b);
        if (factPoint)
          b.setInsertionPoint(factPoint);
        Block *saved = handler;
        handler = nullptr;
        n = constraint(arg->constraint, true);
        handler = saved;
      }
      if (!n)
        return v;
      numbers.push_back({q.var.kid, n});
    }
  }
  KidScope scope(kids);
  for (auto [kid, n] : numbers)
    kids.insert(kid, n);
  switch (td->kind) {
  case sail::TypeDef::Kind::Abbrev:
    if (td->abbrev->kind != sail::TypeArg::Kind::Type)
      return v;
    return refineWith(v, td->abbrev->type, inner, depth + 1);
  case sail::TypeDef::Kind::Record:
    if (!structType)
      return v;
    return refineFields(
        [&](size_t, StringRef field) -> const sail::Type * {
          for (const sail::RecordField &f : td->fields)
            if (f.id.name == field)
              return f.type;
          return nullptr;
        },
        inner);
  case sail::TypeDef::Kind::Variant:
    if (!structType)
      return v;
    return refineFields(
        [&](size_t, StringRef field) -> const sail::Type * {
          for (const sail::TypeUnion &tu : td->unions)
            if (tu.id.name == field)
              return tu.type;
          return nullptr;
        },
        inner);
  case sail::TypeDef::Kind::Bitfield:
    if (!structType)
      return v;
    return refineFields(
        [&](size_t, StringRef) -> const sail::Type * {
          return td->bitfieldType;
        },
        inner);
  case sail::TypeDef::Kind::Enum:
  case sail::TypeDef::Kind::Abstract:
    return v;
  }
  return v;
}

/// Evaluates the width of a bitvector from the type of a node.
Value BodyImporter::widthOf(const sail::Annotation &annot) {
  const sail::Type *t = annot.type;
  for (unsigned depth = 0; t && depth < 16; ++depth) {
    if (t->kind == sail::Type::Kind::Exist) {
      t = t->result;
      continue;
    }
    if (t->kind == sail::Type::Kind::Id) {
      std::string name = idName(t->id);
      if (name == "bit")
        return intConst(1);
      const sail::TypeDef *td = m.typeDef(name);
      if (td && td->kind == sail::TypeDef::Kind::Abbrev && td->quant.empty() &&
          td->abbrev->kind == sail::TypeArg::Kind::Type) {
        t = td->abbrev->type;
        continue;
      }
    }
    break;
  }
  if (t && t->kind == sail::Type::Kind::App && t->args.size() == 1) {
    std::string name = idName(t->id);
    if (name == "bitvector" || name == "bits")
      return typeArgNexp(t->args[0], false);
  }
  return fail("no width for a part of a bitvector");
}

//===----------------------------------------------------------------------===//
// BodyImporter: patterns
//===----------------------------------------------------------------------===//

/// Binds the identifiers of a pattern that must match, where a failed test
/// is an error.
void BodyImporter::bindIrrefutable(const sail::Pat *p, Value v) {
  Block *failure = newBlock();
  matchPat(p, v, failure);
  if (failure->hasNoPredecessors()) {
    failure->erase();
    return;
  }
  OpBuilder::InsertionGuard guard(b);
  b.setInsertionPointToEnd(failure);
  ISA::UnreachableOp::create(b, loc, "pattern match failure",
                             ISA::ErrorCode::UNR);
}

/// Tests a value against a pattern and binds the identifiers of the pattern
/// in the current scope. A failed test branches to the failure block, and
/// importing continues where every test succeeded.
void BodyImporter::matchPat(const sail::Pat *p, Value v, Block *failure) {
  LocGuard guard(*this, p->annot.loc);
  using K = sail::Pat::Kind;
  switch (p->kind) {
  case K::Wild:
    return;
  case K::Lit: {
    const sail::Lit &lit = cast<sail::LitPat>(p)->lit;
    if (lit.kind == sail::Lit::Kind::Unit)
      return;
    test(equal(v, literal(lit)), failure);
    return;
  }
  case K::Id: {
    const sail::Id &id = cast<sail::IdPat>(p)->id;
    std::string name = idName(id);
    if (auto enumType = dyn_cast<ISA::EnumType>(v.getType()))
      if (enumType.getLabelIndex(name)) {
        Value label = ISA::EnumConstantOp::create(b, loc, enumType,
                                                  StringAttr::get(ctx, name));
        test(ISA::EnumEqOp::create(b, loc, v, label), failure);
        return;
      }
    bind(id.name, v);
    return;
  }
  case K::Typ:
    matchPat(cast<sail::TypPatNode>(p)->pat, v, failure);
    return;
  case K::Var: {
    auto *var = cast<sail::VarPat>(p);
    if (var->typPat->kind == sail::TypPat::Kind::Var &&
        isa<ap::IntType>(v.getType()))
      kids.insert(var->typPat->kid, v);
    matchPat(var->pat, v, failure);
    return;
  }
  case K::As: {
    auto *as = cast<sail::AsPat>(p);
    bind(as->id.name, v);
    matchPat(as->pat, v, failure);
    return;
  }
  case K::Or: {
    auto *o = cast<sail::BinaryPat>(p);
    Block *alternative = newBlock();
    Block *success = newBlock();
    matchPat(o->lhs, v, alternative);
    branch(success);
    b.setInsertionPointToEnd(alternative);
    matchPat(o->rhs, v, failure);
    branch(success);
    continueAt(success);
    return;
  }
  case K::App: {
    auto *a = cast<sail::AppPat>(p);
    std::string ctor = idName(a->id);
    auto structType = dyn_cast<hw::StructType>(v.getType());
    if (!structType || !structType.getFieldIndex("tag") ||
        !structType.getFieldIndex(ctor)) {
      fail("constructor pattern " + ctor + " on a value that is not its union");
      return;
    }
    auto enumType = cast<ISA::EnumType>(structType.getFieldType("tag"));
    Value tag = field(v, "tag");
    Value label = ISA::EnumConstantOp::create(b, loc, enumType,
                                              StringAttr::get(ctx, ctor));
    test(ISA::EnumEqOp::create(b, loc, tag, label), failure);
    Value payload = field(v, ctor);
    if (a->args.size() == 1) {
      matchPat(a->args[0], payload, failure);
    } else if (!a->args.empty()) {
      for (auto [i, arg] : llvm::enumerate(a->args))
        matchPat(arg, field(payload, (Twine(i)).str()), failure);
    }
    return;
  }
  case K::Tuple: {
    for (auto [i, element] : llvm::enumerate(cast<sail::ListPat>(p)->elements))
      matchPat(element, field(v, (Twine(i)).str()), failure);
    return;
  }
  case K::Struct: {
    for (const sail::FieldPat &f : cast<sail::StructPat>(p)->fields)
      matchPat(f.pat, field(v, f.field.name), failure);
    return;
  }
  case K::VectorConcat: {
    // The parts are taken from the most significant bits of the value.
    if (!isa<ap::BitsType>(v.getType())) {
      fail("concatenation pattern on a value that is not a bitvector");
      return;
    }
    Value offset = ap::BitsWidthOp::create(b, loc, v);
    for (const sail::Pat *part : cast<sail::ListPat>(p)->elements) {
      Value width = widthOf(part->annot);
      if (failed)
        return;
      offset = ap::IntSubOp::create(b, loc, offset, width);
      matchPat(part, ap::BitsExtractOp::create(b, loc, v, offset, width),
               failure);
    }
    return;
  }
  case K::Vector: {
    auto elements = cast<sail::ListPat>(p)->elements;
    if (isa<ap::BitsType>(v.getType())) {
      Value width = ap::BitsWidthOp::create(b, loc, v);
      for (auto [i, element] : llvm::enumerate(elements)) {
        Value lo = ap::IntSubOp::create(b, loc, width, intConst(i + 1));
        matchPat(element, ap::BitsExtractOp::create(b, loc, v, lo, intConst(1)),
                 failure);
      }
      return;
    }
    if (isa<ISA::ArrayType>(v.getType())) {
      size_t n = elements.size();
      for (auto [i, element] : llvm::enumerate(elements))
        matchPat(element,
                 ISA::ArrayGetOp::create(b, loc, v, intConst(n - 1 - i)),
                 failure);
      return;
    }
    fail("vector pattern on a value that is neither a bitvector nor a vector");
    return;
  }
  case K::Not:
  case K::VectorSubrange:
  case K::List:
  case K::Cons:
  case K::StringAppend:
    fail("unsupported pattern");
    return;
  }
}

//===----------------------------------------------------------------------===//
// BodyImporter: expressions
//===----------------------------------------------------------------------===//

Value BodyImporter::literal(const sail::Lit &lit) {
  switch (lit.kind) {
  case sail::Lit::Kind::Unit:
    return unit();
  case sail::Lit::Kind::True:
    return boolConst(true);
  case sail::Lit::Kind::False:
    return boolConst(false);
  case sail::Lit::Kind::Num:
    return integer(lit.num);
  case sail::Lit::Kind::Hex:
  case sail::Lit::Kind::Bin: {
    std::string digits;
    for (char c : lit.text)
      if (c != '_')
        digits.push_back(c);
    bool hex = lit.kind == sail::Lit::Kind::Hex;
    unsigned width = digits.size() * (hex ? 4 : 1);
    APInt bits =
        width ? APInt(width, digits, hex ? 16 : 2) : APInt::getZeroWidth();
    return ap::BitsConstantOp::create(b, loc, ap::BitsAttr::get(ctx, bits));
  }
  case sail::Lit::Kind::String:
    return ISA::StringConstantOp::create(b, loc, lit.text);
  case sail::Lit::Kind::Real: {
    auto toAPInt = [](const sail::Integer &i) {
      return i.isBig() ? APInt(i.big.size() * 4 + 2, i.big, 10)
                       : APInt(64, i.value, true);
    };
    return ap::RealConstantOp::create(
        b, loc, ap::RealAttr::get(ctx, toAPInt(lit.num), toAPInt(lit.den)));
  }
  }
  return fail("unsupported literal");
}

Value BodyImporter::readId(const sail::Id &id, Type type) {
  std::string name = idName(id);
  Binding binding = vars.lookup(name);
  if (binding.value) {
    if (binding.isMutable)
      return var::LoadOp::create(b, loc, binding.value);
    return binding.value;
  }
  if (const sail::TypeDef *td = m.labelEnums.lookup(name)) {
    SmallVector<Attribute> labels;
    for (const sail::EnumMember &member : td->members)
      labels.push_back(StringAttr::get(ctx, member.id.name));
    auto type = ISA::EnumType::get(ctx, StringAttr::get(ctx, td->id.name),
                                   ArrayAttr::get(ctx, labels));
    return ISA::EnumConstantOp::create(b, loc, type,
                                       StringAttr::get(ctx, name));
  }
  if (var::GlobalOp global = m.getRegister(name)) {
    Value ref = var::GlobalRefOp::create(
        b, loc, var::RefType::get(ctx, global.getType()),
        FlatSymbolRefAttr::get(global.getSymNameAttr()));
    return var::LoadOp::create(b, loc, ref);
  }
  if (func::FuncOp let = m.getLet(name))
    return call(let, {});
  return unsupported("unknown identifier " + name, type);
}

Value BodyImporter::call(func::FuncOp callee, ArrayRef<Value> args) {
  FunctionType type = callee.getFunctionType();
  if (!llvm::equal(type.getInputs(), ValueRange(args).getTypes()))
    return fail("arguments do not match the type of " + callee.getSymName(),
                type.getNumResults() ? type.getResult(0) : Type());
  if (handler) {
    Block *normal = newBlock();
    auto invoke = ISA::InvokeOp::create(
        b, loc, type.getResults(), callee.getSymNameAttr(), args, ValueRange{},
        ValueRange{}, ArrayAttr(), ArrayAttr(), normal, handler);
    b.setInsertionPointToEnd(normal);
    return invoke.getResult(0);
  }
  return func::CallOp::create(b, loc, callee, args).getResult(0);
}

/// Imports an expression and continues in an open block, so that the caller
/// may emit operations after an expression that throws or returns.
Value BodyImporter::exp(const sail::Exp *e) {
  // An expression that refers to a register whose type cannot be lowered
  // traps when its type lowers and a child cannot be imported on its own.
  StringRef reg = failed ? StringRef() : m.unlowerableRegister(e);
  if (!reg.empty())
    if (Type type = lower(e->annot.type)) {
      bool trap = isa<sail::IdExp>(e);
      visitChildren(
          e,
          [&](const sail::Exp *child) {
            if (!m.importable(child, subst))
              trap = true;
          },
          [&](const sail::Id &id) {
            if (m.unlowerableRegisterId(id))
              trap = true;
          });
      if (trap) {
        LocGuard guard(*this, e->annot.loc);
        return unsupported("a use of the register " + reg +
                               ", whose type cannot be lowered",
                           type);
      }
    }
  Value v = expAt(e);
  ensureOpen();
  return v;
}

Value BodyImporter::expAt(const sail::Exp *e) {
  if (failed)
    return poison(intType());
  ensureOpen();
  LocGuard guard(*this, e->annot.loc);
  using K = sail::Exp::Kind;
  switch (e->kind) {
  case K::Block: {
    Scope scope(vars);
    Value result;
    for (const sail::Exp *item : cast<sail::ListExp>(e)->elements)
      result = exp(item);
    return result ? result : unit();
  }
  case K::Id:
    return readId(cast<sail::IdExp>(e)->id, lower(e->annot.type));
  case K::Lit:
    return literal(cast<sail::LitExp>(e)->lit);
  case K::Typ:
    return exp(cast<sail::TypExp>(e)->exp);
  case K::App:
    return app(cast<sail::AppExp>(e));
  case K::Tuple: {
    SmallVector<Value> elements;
    for (const sail::Exp *element : cast<sail::ListExp>(e)->elements)
      elements.push_back(exp(element));
    return tuple(elements);
  }
  case K::If:
    return ifExp(cast<sail::IfExp>(e));
  case K::Loop:
    return loopExp(cast<sail::LoopExp>(e));
  case K::For:
    return forExp(cast<sail::ForExp>(e));
  case K::Vector:
    return vectorExp(cast<sail::ListExp>(e));
  case K::VectorAppend: {
    auto *a = cast<sail::BinaryExp>(e);
    Value lhs = exp(a->lhs);
    Value rhs = exp(a->rhs);
    if (!isa<ap::BitsType>(lhs.getType()) || !isa<ap::BitsType>(rhs.getType()))
      return fail("append of values that are not bitvectors");
    return ap::BitsConcatOp::create(b, loc, ValueRange{lhs, rhs});
  }
  case K::Struct:
    return structExp(cast<sail::StructExp>(e));
  case K::StructUpdate: {
    auto *u = cast<sail::StructUpdateExp>(e);
    Value record = exp(u->exp);
    for (const sail::FExp *f : u->fields) {
      Value v = exp(f->value);
      if (failed)
        return record;
      record = hw::StructInjectOp::create(b, loc, record, f->field.name, v);
    }
    return record;
  }
  case K::Field: {
    auto *f = cast<sail::FieldExp>(e);
    return field(exp(f->exp), f->field.name);
  }
  case K::Match:
    return matchExp(cast<sail::MatchExp>(e));
  case K::Try:
    return tryExp(cast<sail::MatchExp>(e));
  case K::Let: {
    auto *l = cast<sail::LetExp>(e);
    Value v = exp(l->value);
    Scope scope(vars);
    KidScope kidScope(kids);
    bindIrrefutable(l->pat, v);
    return exp(l->body);
  }
  case K::Assign: {
    auto *a = cast<sail::AssignExp>(e);
    assign(a->lexp, exp(a->value));
    return unit();
  }
  case K::Var:
    return varExp(cast<sail::VarExp>(e));
  case K::Sizeof:
    return nexp(cast<sail::SizeofExp>(e)->nexp);
  case K::Constraint:
    return constraint(cast<sail::ConstraintExp>(e)->constraint);
  case K::Return: {
    Value v = exp(cast<sail::UnaryExp>(e)->exp);
    if (terminated())
      return v;
    if (!resultType)
      return fail("return outside of a function");
    if (v.getType() != resultType)
      return fail("returned value does not match the type of the function");
    func::ReturnOp::create(b, loc, v);
    return poison(lower(e->annot.type) ? lower(e->annot.type) : m.unitType());
  }
  case K::Exit: {
    exp(cast<sail::UnaryExp>(e)->exp);
    ensureOpen();
    ISA::UnreachableOp::create(b, loc, "exit", ISA::ErrorCode::UNR);
    Type type = lower(e->annot.type);
    return poison(type ? type : m.unitType());
  }
  case K::Throw: {
    Value payload = exp(cast<sail::UnaryExp>(e)->exp);
    throwExp(payload);
    Type type = lower(e->annot.type);
    return poison(type ? type : m.unitType());
  }
  case K::Assert: {
    auto *a = cast<sail::BinaryExp>(e);
    Value cond = exp(a->lhs);
    std::string message = "assertion failed";
    if (auto *lit = dyn_cast<sail::LitExp>(a->rhs);
        lit && lit->lit.kind == sail::Lit::Kind::String)
      message = lit->lit.text.str();
    check(cond, message);
    return unit();
  }
  case K::Config: {
    Type type = lower(e->annot.type);
    if (!type)
      return fail("cannot lower the type of a configuration value");
    func::FuncOp accessor =
        m.configAccessor(cast<sail::ConfigExp>(e)->key, type, loc);
    if (!accessor)
      return fail("cannot read the configuration", type);
    return refine(call(accessor, {}), e->annot.type);
  }
  case K::List:
  case K::Cons:
  case K::Ref:
  case K::Undef:
  case K::InternalPlet:
  case K::InternalReturn:
  case K::InternalValue:
  case K::InternalAssume:
    return fail("unsupported expression");
  }
  return fail("unsupported expression");
}

Value BodyImporter::ifExp(const sail::IfExp *e) {
  Type type = lower(e->annot.type);
  if (!type)
    return fail("cannot lower the type of a conditional");
  Value cond = exp(e->cond);
  Block *thenBlock = newBlock();
  Block *elseBlock = newBlock();
  Block *joinBlock = newBlock();
  joinBlock->addArgument(type, loc);
  if (!terminated())
    cf::CondBranchOp::create(b, loc, cond, thenBlock, elseBlock);
  b.setInsertionPointToEnd(thenBlock);
  join(joinBlock, exp(e->thenExp));
  b.setInsertionPointToEnd(elseBlock);
  join(joinBlock, exp(e->elseExp));
  continueAt(joinBlock);
  return joinBlock->getArgument(0);
}

Value BodyImporter::matchExp(const sail::MatchExp *e) {
  Type type = lower(e->annot.type);
  if (!type)
    return fail("cannot lower the type of a match");
  Value subject = exp(e->exp);
  Block *joinBlock = newBlock();
  joinBlock->addArgument(type, loc);
  for (const sail::PExp *arm : e->arms) {
    if (failed)
      break;
    LocGuard guard(*this, arm->annot.loc);
    Block *next = newBlock();
    {
      Scope scope(vars);
      KidScope kidScope(kids);
      matchPat(arm->pat, subject, next);
      if (arm->guard)
        test(exp(arm->guard), next);
      join(joinBlock, exp(arm->body));
    }
    b.setInsertionPointToEnd(next);
  }
  if (!terminated())
    ISA::UnreachableOp::create(b, loc, "match failure", ISA::ErrorCode::UNR);
  continueAt(joinBlock);
  return joinBlock->getArgument(0);
}

Value BodyImporter::throwExp(Value payload) {
  ISA::ExceptionTypeOp type = m.exceptionType(loc);
  if (!type || payload.getType() != type.getPayload())
    return fail("throw of a value that is not an exception");
  Value exception = ISA::ExceptionCreateOp::create(
      b, loc, FlatSymbolRefAttr::get(type.getSymNameAttr()), payload);
  if (handler)
    cf::BranchOp::create(b, loc, handler, exception);
  else
    ISA::ThrowOp::create(b, loc, exception);
  return {};
}

Value BodyImporter::tryExp(const sail::MatchExp *e) {
  Type type = lower(e->annot.type);
  ISA::ExceptionTypeOp exceptionType = m.exceptionType(loc);
  if (!type || !exceptionType)
    return fail("cannot import a try expression");
  Block *outer = handler;
  Block *handlerBlock = newBlock();
  Value exception =
      handlerBlock->addArgument(ISA::ExceptionType::get(ctx), loc);
  Block *joinBlock = newBlock();
  joinBlock->addArgument(type, loc);
  handler = handlerBlock;
  Value v = exp(e->exp);
  handler = outer;
  join(joinBlock, v);

  continueAt(handlerBlock);
  auto symbol = FlatSymbolRefAttr::get(exceptionType.getSymNameAttr());
  Value payload = ISA::ExceptionPayloadOp::create(
      b, loc, exceptionType.getPayload(), exception, symbol);
  for (const sail::PExp *arm : e->arms) {
    if (failed)
      break;
    Block *next = newBlock();
    {
      Scope scope(vars);
      KidScope kidScope(kids);
      matchPat(arm->pat, payload, next);
      if (arm->guard)
        test(exp(arm->guard), next);
      join(joinBlock, exp(arm->body));
    }
    b.setInsertionPointToEnd(next);
  }
  if (!terminated()) {
    if (handler)
      cf::BranchOp::create(b, loc, handler, exception);
    else
      ISA::ThrowOp::create(b, loc, exception);
  }
  continueAt(joinBlock);
  return joinBlock->getArgument(0);
}

Value BodyImporter::loopExp(const sail::LoopExp *e) {
  Block *body = newBlock();
  Block *exit = newBlock();
  if (e->loop == sail::LoopKind::While) {
    Block *header = newBlock();
    branch(header);
    b.setInsertionPointToEnd(header);
    Value cond = exp(e->cond);
    if (!terminated())
      cf::CondBranchOp::create(b, loc, cond, body, exit);
    b.setInsertionPointToEnd(body);
    exp(e->body);
    branch(header);
  } else {
    branch(body);
    b.setInsertionPointToEnd(body);
    exp(e->body);
    ensureOpen();
    Value cond = exp(e->cond);
    if (!terminated())
      cf::CondBranchOp::create(b, loc, cond, exit, body);
  }
  continueAt(exit);
  return unit();
}

/// Imports a foreach loop, which evaluates its bounds and step once and runs
/// while the index has not passed the second bound.
Value BodyImporter::forExp(const sail::ForExp *e) {
  Value from = exp(e->from);
  Value to = exp(e->to);
  Value step = exp(e->step);
  bool up = e->order == sail::Order::Inc;
  Block *header = newBlock();
  Value index = header->addArgument(intType(), loc);
  Block *body = newBlock();
  Block *exit = newBlock();
  branch(header, from);
  b.setInsertionPointToEnd(header);
  Value cond = icmp(up ? Predicate::le : Predicate::ge, index, to);
  cf::CondBranchOp::create(b, loc, cond, body, exit);
  b.setInsertionPointToEnd(body);
  {
    Scope scope(vars);
    bind(e->var.name, index);
    exp(e->body);
  }
  if (!terminated()) {
    Value next = up ? ap::IntAddOp::create(b, loc, index, step).getResult()
                    : ap::IntSubOp::create(b, loc, index, step).getResult();
    branch(header, next);
  }
  continueAt(exit);
  return unit();
}

Value BodyImporter::vectorExp(const sail::ListExp *e) {
  Type type = lower(e->annot.type);
  SmallVector<Value> elements;
  for (const sail::Exp *element : e->elements)
    elements.push_back(exp(element));
  if (isa_and_nonnull<ap::BitsType>(type)) {
    if (elements.empty())
      return ap::BitsConstantOp::create(
          b, loc, ap::BitsAttr::get(ctx, APInt::getZeroWidth()));
    return ap::BitsConcatOp::create(b, loc, elements);
  }
  auto arrayType = dyn_cast_or_null<ISA::ArrayType>(type);
  if (!arrayType)
    return fail("unsupported vector");
  if (elements.empty())
    return ISA::ArrayFillOp::create(b, loc, arrayType, intConst(0),
                                    poison(arrayType.getElementType()));
  // Vectors are indexed from the end, so the first element of a literal has
  // the highest index.
  size_t n = elements.size();
  Value array = ISA::ArrayFillOp::create(b, loc, arrayType, intConst(n),
                                         elements.front());
  for (auto [i, element] : llvm::enumerate(elements))
    if (i > 0)
      array =
          ISA::ArraySetOp::create(b, loc, array, intConst(n - 1 - i), element);
  return array;
}

Value BodyImporter::structExp(const sail::StructExp *e) {
  auto type = dyn_cast_or_null<hw::StructType>(lower(e->annot.type));
  if (!type)
    return fail("cannot lower the type of a struct");
  llvm::StringMap<Value> values;
  for (const sail::FExp *f : e->fields)
    values[f->field.name] = exp(f->value);
  SmallVector<Value> fields;
  for (const hw::StructType::FieldInfo &f : type.getElements()) {
    Value v = values.lookup(f.name.getValue());
    if (!v || v.getType() != f.type)
      return fail("struct does not match its type");
    fields.push_back(v);
  }
  return hw::StructCreateOp::create(b, loc, type, fields);
}

Value BodyImporter::varExp(const sail::VarExp *e) {
  Value v = exp(e->value);
  StringRef name;
  if (auto *id = dyn_cast<sail::IdLExp>(e->lexp))
    name = id->id.name;
  else if (auto *typ = dyn_cast<sail::TypLExp>(e->lexp))
    name = typ->id.name;
  else
    return fail("unsupported declaration");
  Value ref;
  {
    OpBuilder::InsertionGuard guard(b);
    b.setInsertionPointToStart(&region.front());
    ref = var::LocalOp::create(b, loc, var::RefType::get(ctx, v.getType()));
  }
  var::StoreOp::create(b, loc, v, ref);
  Scope scope(vars);
  bind(name, ref, /*isMutable=*/true);
  return exp(e->body);
}

Value BodyImporter::readLExp(const sail::LExp *le) {
  switch (le->kind) {
  case sail::LExp::Kind::Id:
    return readId(cast<sail::IdLExp>(le)->id);
  case sail::LExp::Kind::Typ:
    return readId(cast<sail::TypLExp>(le)->id);
  case sail::LExp::Kind::Field: {
    auto *f = cast<sail::FieldLExp>(le);
    return field(readLExp(f->lexp), f->field.name);
  }
  case sail::LExp::Kind::Vector: {
    auto *v = cast<sail::VectorLExp>(le);
    Value base = readLExp(v->lexp);
    Value index = exp(v->index);
    if (isa<ap::BitsType>(base.getType()))
      return ap::BitsExtractOp::create(b, loc, base, index, intConst(1));
    if (isa<ISA::ArrayType>(base.getType()))
      return ISA::ArrayGetOp::create(b, loc, base, index);
    return fail("index of a value that is neither a bitvector nor a vector");
  }
  default:
    return fail("unsupported assignment target");
  }
}

/// Assigns to a target. A part of a variable is updated by reading the
/// variable, replacing the part, and assigning the result to the variable.
void BodyImporter::assign(const sail::LExp *le, Value v) {
  if (failed)
    return;
  switch (le->kind) {
  case sail::LExp::Kind::Id:
  case sail::LExp::Kind::Typ: {
    StringRef name = le->kind == sail::LExp::Kind::Id
                         ? cast<sail::IdLExp>(le)->id.name
                         : cast<sail::TypLExp>(le)->id.name;
    Binding binding = vars.lookup(name);
    if (binding.value) {
      if (!binding.isMutable) {
        fail("assignment to an immutable variable " + name);
        return;
      }
      var::StoreOp::create(b, loc, v, binding.value);
      return;
    }
    if (var::GlobalOp global = m.getRegister(name)) {
      if (global.getType() != v.getType()) {
        fail("assigned value does not match the type of " + name);
        return;
      }
      Value ref = var::GlobalRefOp::create(
          b, loc, var::RefType::get(ctx, global.getType()),
          FlatSymbolRefAttr::get(global.getSymNameAttr()));
      var::StoreOp::create(b, loc, v, ref);
      return;
    }
    unsupported("assignment to an unknown variable " + name, v.getType());
    return;
  }
  case sail::LExp::Kind::Field: {
    auto *f = cast<sail::FieldLExp>(le);
    Value base = readLExp(f->lexp);
    if (failed)
      return;
    assign(f->lexp, hw::StructInjectOp::create(b, loc, base, f->field.name, v));
    return;
  }
  case sail::LExp::Kind::Vector: {
    auto *vec = cast<sail::VectorLExp>(le);
    Value base = readLExp(vec->lexp);
    Value index = exp(vec->index);
    if (isa<ap::BitsType>(base.getType()))
      assign(vec->lexp, ap::BitsInsertOp::create(b, loc, base, index, v));
    else if (isa<ISA::ArrayType>(base.getType()))
      assign(vec->lexp, ISA::ArraySetOp::create(b, loc, base, index, v));
    else
      fail("index of a value that is neither a bitvector nor a vector");
    return;
  }
  case sail::LExp::Kind::VectorRange: {
    auto *r = cast<sail::VectorRangeLExp>(le);
    Value base = readLExp(r->lexp);
    exp(r->high);
    Value lo = exp(r->low);
    if (!isa<ap::BitsType>(base.getType())) {
      fail("range of a value that is not a bitvector");
      return;
    }
    assign(r->lexp, ap::BitsInsertOp::create(b, loc, base, lo, v));
    return;
  }
  case sail::LExp::Kind::Tuple: {
    for (auto [i, element] :
         llvm::enumerate(cast<sail::ListLExp>(le)->elements))
      assign(element, field(v, (Twine(i)).str()));
    return;
  }
  case sail::LExp::Kind::VectorConcat: {
    if (!isa<ap::BitsType>(v.getType())) {
      fail("concatenation target for a value that is not a bitvector");
      return;
    }
    Value offset = ap::BitsWidthOp::create(b, loc, v);
    for (const sail::LExp *part : cast<sail::ListLExp>(le)->elements) {
      Value width = widthOf(part->annot);
      if (failed)
        return;
      offset = ap::IntSubOp::create(b, loc, offset, width);
      assign(part, ap::BitsExtractOp::create(b, loc, v, offset, width));
    }
    return;
  }
  case sail::LExp::Kind::Deref:
    fail("unsupported assignment through a register reference");
    return;
  }
}

Value BodyImporter::shortCircuit(const sail::AppExp *e, bool isAnd) {
  if (e->args.size() != 2)
    return fail("boolean operator without two operands", b.getI1Type());
  Value lhs = exp(e->args[0]);
  Block *rhsBlock = newBlock();
  Block *joinBlock = newBlock();
  joinBlock->addArgument(b.getI1Type(), loc);
  if (!terminated()) {
    if (isAnd)
      cf::CondBranchOp::create(b, loc, lhs, rhsBlock, ValueRange{}, joinBlock,
                               ValueRange{boolConst(false)});
    else
      cf::CondBranchOp::create(b, loc, lhs, joinBlock,
                               ValueRange{boolConst(true)}, rhsBlock,
                               ValueRange{});
  }
  b.setInsertionPointToEnd(rhsBlock);
  join(joinBlock, exp(e->args[1]));
  continueAt(joinBlock);
  return joinBlock->getArgument(0);
}

Value BodyImporter::construct(const sail::AppExp *e, StringRef ctor,
                              ArrayRef<Value> args) {
  auto type = dyn_cast_or_null<hw::StructType>(lower(e->annot.type));
  if (!type || !type.getFieldIndex("tag") || !type.getFieldIndex(ctor))
    return fail("cannot lower the type of constructor " + ctor);
  Value payload = args.empty()       ? unit()
                  : args.size() == 1 ? args.front()
                                     : tuple(args);
  SmallVector<Value> fields;
  for (const hw::StructType::FieldInfo &f : type.getElements()) {
    if (f.name.getValue() == "tag")
      fields.push_back(ISA::EnumConstantOp::create(b, loc, f.type,
                                                   StringAttr::get(ctx, ctor)));
    else if (f.name.getValue() == ctor)
      fields.push_back(payload);
    else
      fields.push_back(poison(f.type));
  }
  if (payload.getType() != type.getFieldType(ctor))
    return fail("payload does not match constructor " + ctor, type);
  return hw::StructCreateOp::create(b, loc, type, fields);
}

Value BodyImporter::app(const sail::AppExp *e) {
  std::string name = idName(e->id);
  if (name == "and_bool")
    return shortCircuit(e, true);
  if (name == "or_bool")
    return shortCircuit(e, false);
  SmallVector<Value> args;
  for (const sail::Exp *arg : e->args)
    args.push_back(exp(arg));
  if (failed)
    return poison(intType());
  if (m.ctorUnions.count(name))
    return construct(e, name, args);
  if (std::optional<Value> result = builtin(name, args, e))
    return *result;
  // The undefined value of an enumeration is an unspecified label.
  if (StringRef(name).starts_with("undefined_") && args.size() == 1)
    if (auto enumType = dyn_cast_or_null<ISA::EnumType>(lower(e->annot.type)))
      return arbitrary(enumType, {});
  SmallVector<std::pair<StringRef, Type>> inst;
  for (const sail::TypeBinding &binding : e->annot.inst)
    inst.push_back({binding.kid, lower(binding.type)});
  func::FuncOp callee = m.getFunction(name, inst, loc);
  if (!callee)
    return unsupported("cannot call " + name, lower(e->annot.type));
  Value result = call(callee, args);
  if (m.isAbstract(name))
    result = refine(result, e->annot.type);
  return result;
}

Value BodyImporter::arbitrary(Type type, ArrayRef<Value> shape,
                              ArrayRef<int64_t> ranges) {
  return ISA::ArbitraryOp::create(
      b, loc, type, shape,
      ranges.empty() ? DenseI64ArrayAttr() : b.getDenseI64ArrayAttr(ranges));
}

/// Divides rounding towards zero.
Value BodyImporter::tdiv(Value lhs, Value rhs) {
  check(icmp(Predicate::ne, rhs, intConst(0)), "division by zero");
  Value q = ap::IntFDivOp::create(b, loc, ap::IntAbsOp::create(b, loc, lhs),
                                  ap::IntAbsOp::create(b, loc, rhs));
  Value negative =
      arith::XOrIOp::create(b, loc, icmp(Predicate::lt, lhs, intConst(0)),
                            icmp(Predicate::lt, rhs, intConst(0)));
  return select(negative, ap::IntNegOp::create(b, loc, q), q);
}

/// Imports a primitive of the Sail library as operations, or returns nullopt
/// for a call that is not to one.
std::optional<Value> BodyImporter::builtin(StringRef name, ArrayRef<Value> args,
                                           const sail::AppExp *e) {
  auto n = [&](size_t count) { return args.size() == count; };
  auto bits = [&](size_t i) { return isa<ap::BitsType>(args[i].getType()); };
  auto ints = [&](size_t i) { return isa<ap::IntType>(args[i].getType()); };
  auto width = [&](Value v) { return ap::BitsWidthOp::create(b, loc, v); };

  if ((name == "eq_bits" || name == "eq_bit" || name == "neq_bits") && n(2) &&
      bits(0) && bits(1))
    return ap::BitsCmpOp::create(
               b, loc, name == "neq_bits" ? Predicate::ne : Predicate::eq,
               args[0], args[1])
        .getResult();
  static const std::pair<const char *, Predicate> intCompares[] = {
      {"eq_int", Predicate::eq}, {"neq_int", Predicate::ne},
      {"lt_int", Predicate::lt}, {"lteq_int", Predicate::le},
      {"gt_int", Predicate::gt}, {"gteq_int", Predicate::ge}};
  for (auto [op, predicate] : intCompares)
    if (name == op && n(2) && ints(0) && ints(1))
      return icmp(predicate, args[0], args[1]);
  if ((name == "eq_bool" || name == "eq_string" || name == "eq_anything") &&
      n(2))
    return equal(args[0], args[1]);
  if ((name == "neq_bool" || name == "neq_anything") && n(2))
    return noti(equal(args[0], args[1]));
  if (name == "eq_unit" && n(2))
    return boolConst(true);
  if (name == "not_bool" && n(1))
    return noti(args[0]);
  if (name == "and_bool_no_flow" && n(2))
    return andi(args[0], args[1]);
  if (name == "or_bool_no_flow" && n(2))
    return ori(args[0], args[1]);

  if (n(2) && bits(0) && bits(1)) {
    if (name == "add_bits")
      return ap::BitsAddOp::create(b, loc, args[0], args[1]).getResult();
    if (name == "sub_bits" || name == "sub_vec")
      return ap::BitsSubOp::create(b, loc, args[0], args[1]).getResult();
    if (name == "and_vec")
      return ap::BitsAndOp::create(b, loc, args[0], args[1]).getResult();
    if (name == "or_vec")
      return ap::BitsOrOp::create(b, loc, args[0], args[1]).getResult();
    if (name == "xor_vec")
      return ap::BitsXorOp::create(b, loc, args[0], args[1]).getResult();
    if (name == "bitvector_concat" || name == "append_64")
      return ap::BitsConcatOp::create(b, loc, ValueRange{args[0], args[1]})
          .getResult();
    if (name == "shift_bits_left")
      return ap::BitsShlOp::create(b, loc, args[0],
                                   ap::BitsToUIntOp::create(b, loc, args[1]))
          .getResult();
    if (name == "shift_bits_right")
      return ap::BitsLShrOp::create(b, loc, args[0],
                                    ap::BitsToUIntOp::create(b, loc, args[1]))
          .getResult();
  }
  if (n(2) && bits(0) && ints(1)) {
    if (name == "add_bits_int" || name == "sub_vec_int") {
      Value rhs = ap::IntExtractOp::create(b, loc, args[1], intConst(0),
                                           width(args[0]));
      if (name == "add_bits_int")
        return ap::BitsAddOp::create(b, loc, args[0], rhs).getResult();
      return ap::BitsSubOp::create(b, loc, args[0], rhs).getResult();
    }
    if (name == "sail_shiftleft")
      return ap::BitsShlOp::create(b, loc, args[0], args[1]).getResult();
    if (name == "sail_shiftright")
      return ap::BitsLShrOp::create(b, loc, args[0], args[1]).getResult();
    if (name == "sail_arith_shiftright")
      return ap::BitsAShrOp::create(b, loc, args[0], args[1]).getResult();
    if (name == "sail_zero_extend")
      return ap::BitsZExtOp::create(b, loc, args[0], args[1]).getResult();
    if (name == "sail_sign_extend")
      return ap::BitsSExtOp::create(b, loc, args[0], args[1]).getResult();
    if (name == "truncate")
      return ap::BitsExtractOp::create(b, loc, args[0], intConst(0), args[1])
          .getResult();
    if (name == "truncateLSB")
      return ap::BitsExtractOp::create(
                 b, loc, args[0],
                 ap::IntSubOp::create(b, loc, width(args[0]), args[1]), args[1])
          .getResult();
    if (name == "bitvector_access")
      return ap::BitsExtractOp::create(b, loc, args[0], args[1], intConst(1))
          .getResult();
    if (name == "replicate_bits")
      return ap::BitsReplicateOp::create(
                 b, loc, args[0],
                 ap::IntMulOp::create(b, loc, width(args[0]), args[1]))
          .getResult();
  }
  if (name == "not_vec" && n(1) && bits(0))
    return ap::BitsNotOp::create(b, loc, args[0]).getResult();
  if (name == "bitvector_length" && n(1) && bits(0))
    return width(args[0]).getResult();
  if (name == "unsigned" && n(1) && bits(0))
    return ap::BitsToUIntOp::create(b, loc, args[0]).getResult();
  if (name == "signed" && n(1) && bits(0))
    return ap::BitsToSIntOp::create(b, loc, args[0]).getResult();
  if ((name == "dec_str" && n(1) && ints(0)) ||
      (name == "bits_str" && n(1) && bits(0)))
    return ISA::ToStringOp::create(b, loc, args[0]).getResult();
  if (name == "count_leading_zeros" && n(1) && bits(0))
    return ap::IntSubOp::create(
               b, loc,
               ap::IntSubOp::create(b, loc, width(args[0]), intConst(1)),
               ap::BitsHighestSetBitOp::create(b, loc, args[0]))
        .getResult();
  if (name == "count_trailing_zeros" && n(1) && bits(0))
    return ap::BitsLowestSetBitOp::create(b, loc, args[0]).getResult();
  if (name == "subrange_bits" && n(3) && bits(0) && ints(1) && ints(2)) {
    Value w = ap::IntAddOp::create(
        b, loc, ap::IntSubOp::create(b, loc, args[1], args[2]), intConst(1));
    return ap::BitsExtractOp::create(b, loc, args[0], args[2], w).getResult();
  }
  if (name == "update_subrange_bits" && n(4) && bits(0) && bits(3))
    return ap::BitsInsertOp::create(b, loc, args[0], args[2], args[3])
        .getResult();
  if (name == "bitvector_update" && n(3) && bits(0) && bits(2))
    return ap::BitsInsertOp::create(b, loc, args[0], args[1], args[2])
        .getResult();
  if (name == "slice" && n(3) && bits(0))
    return ap::BitsExtractOp::create(b, loc, args[0], args[1], args[2])
        .getResult();
  if (name == "get_slice_int" && n(3) && ints(0) && ints(1) && ints(2))
    return ap::IntExtractOp::create(b, loc, args[1], args[2], args[0])
        .getResult();
  if (name == "sail_zeros" && n(1) && ints(0))
    return ap::IntExtractOp::create(b, loc, intConst(0), intConst(0), args[0])
        .getResult();
  if (name == "sail_ones" && n(1) && ints(0))
    return ap::IntExtractOp::create(b, loc, intConst(-1), intConst(0), args[0])
        .getResult();

  if (n(2) && ints(0) && ints(1)) {
    if (name == "add_int" || name == "add_atom")
      return ap::IntAddOp::create(b, loc, args[0], args[1]).getResult();
    if (name == "sub_int" || name == "sub_atom")
      return ap::IntSubOp::create(b, loc, args[0], args[1]).getResult();
    if (name == "sub_nat")
      return ap::IntMaxOp::create(
                 b, loc, ap::IntSubOp::create(b, loc, args[0], args[1]),
                 intConst(0))
          .getResult();
    if (name == "mult_int" || name == "mult_atom")
      return ap::IntMulOp::create(b, loc, args[0], args[1]).getResult();
    if (name == "max_int")
      return ap::IntMaxOp::create(b, loc, args[0], args[1]).getResult();
    if (name == "min_int")
      return ap::IntMinOp::create(b, loc, args[0], args[1]).getResult();
    if (name == "tdiv_int" || name == "quot_round_zero" ||
        name == "quot_positive_round_zero")
      return tdiv(args[0], args[1]);
    // The remainder of a division rounding toward zero has the sign of the
    // dividend and the magnitude of the remainder of the magnitudes, which
    // folds to a slice for a dividend that is not negative and a power of
    // two.
    if (name == "rem_round_zero" || name == "_tmod_int" ||
        name == "_tmod_int_positive" || name == "rem_positive_round_zero") {
      check(icmp(Predicate::ne, args[1], intConst(0)), "division by zero");
      Value m =
          ap::IntModOp::create(b, loc, ap::IntAbsOp::create(b, loc, args[0]),
                               ap::IntAbsOp::create(b, loc, args[1]));
      return select(icmp(Predicate::lt, args[0], intConst(0)),
                    ap::IntNegOp::create(b, loc, m), m);
    }
    if (name == "ediv_int" || name == "emod_int") {
      check(icmp(Predicate::ne, args[1], intConst(0)), "division by zero");
      Value divisor = ap::IntAbsOp::create(b, loc, args[1]);
      if (name == "emod_int")
        return ap::IntModOp::create(b, loc, args[0], divisor).getResult();
      Value q = ap::IntFDivOp::create(b, loc, args[0], divisor);
      return select(icmp(Predicate::lt, args[1], intConst(0)),
                    ap::IntNegOp::create(b, loc, q), q);
    }
    if (name == "_shl_int" || name == "_shl8" || name == "_shl32" ||
        name == "_shl1")
      return ap::IntShlOp::create(b, loc, args[0], args[1]).getResult();
    if (name == "_shr_int" || name == "_shr32")
      return ap::IntShrOp::create(b, loc, args[0], args[1]).getResult();
  }
  if ((name == "negate_int" || name == "negate_atom") && n(1) && ints(0))
    return ap::IntNegOp::create(b, loc, args[0]).getResult();
  if ((name == "abs_int_atom" || name == "abs_int_plain") && n(1) && ints(0))
    return ap::IntAbsOp::create(b, loc, args[0]).getResult();
  if (name == "pow2" && n(1) && ints(0))
    return ap::IntPowOp::create(b, loc, intConst(2), args[0]).getResult();
  if (name == "__id" && n(1))
    return args[0];

  if (name == "plain_vector_access" && n(2) &&
      isa<ISA::ArrayType>(args[0].getType()))
    return ISA::ArrayGetOp::create(b, loc, args[0], args[1]).getResult();
  if (name == "plain_vector_update" && n(3) &&
      isa<ISA::ArrayType>(args[0].getType()))
    return ISA::ArraySetOp::create(b, loc, args[0], args[1], args[2])
        .getResult();
  if (name == "vector_length" && n(1) && isa<ISA::ArrayType>(args[0].getType()))
    return ISA::ArrayLengthOp::create(b, loc, args[0]).getResult();
  if ((name == "vector_init" || name == "undefined_vector") && n(2) && ints(0))
    return ISA::ArrayFillOp::create(b, loc,
                                    ISA::ArrayType::get(ctx, args[1].getType()),
                                    args[0], args[1])
        .getResult();

  if (name == "concat_str" || name == "string_append")
    if (n(2) && isa<ISA::StringType>(args[0].getType()) &&
        isa<ISA::StringType>(args[1].getType()))
      return ISA::StringConcatOp::create(b, loc, args[0], args[1]).getResult();

  if (name == "undefined_bitvector" && n(1) && ints(0))
    return arbitrary(ap::BitsType::get(ctx), args[0]);
  if (name == "undefined_bit" && n(1))
    return arbitrary(ap::BitsType::get(ctx), intConst(1));
  if (name == "undefined_bool" && n(1))
    return arbitrary(b.getI1Type(), {});
  if ((name == "undefined_int" || name == "undefined_nat") && n(1))
    return arbitrary(intType(), {}, {0});
  if (name == "undefined_range" && n(2) && ints(0) && ints(1))
    return arbitrary(intType(), {args[0], args[1]}, {1});
  if (name == "undefined_unit" && n(1))
    return unit();
  (void)e;
  return std::nullopt;
}
