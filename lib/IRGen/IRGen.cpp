#include "slkit/IRGen/IRGen.h"
#include "mlir/IR/Builders.h"
#include "mlir/IR/BuiltinOps.h"
#include "mlir/IR/Location.h"
#include "llvm/ADT/ScopedHashTable.h"
#include "llvm/ADT/StringMap.h"
#include "llvm/Support/Error.h"

using namespace slkit;
using namespace slkit::ast;
using namespace mlir;

namespace {

class IRGen {
public:
  IRGen(MLIRContext &ctx) : builder(&ctx) {}

  llvm::Expected<OwningOpRef<ModuleOp>> convert(const AST &ast);

private:
  OpBuilder builder;

  // Variable name -> SSA ref value mapping with nested scope support.
  using SymbolTable = llvm::ScopedHashTable<llvm::StringRef, Value>;
  using SymbolScope = llvm::ScopedHashTableScope<llvm::StringRef, Value>;
  SymbolTable symbolTable;

  Location loc(const Position &start, const Position &end);

  // Top-level declarations

  LogicalResult convertDecl(const Decl &decl);
  LogicalResult convertFunc(const Func &func, Location loc);
  LogicalResult convertGlobalStorage(const GlobalStorage &global, Location loc);
  LogicalResult convertTypeDecl(const TypeDecl &typeDecl, Location loc);

  // Expressions

  llvm::Expected<Value> convertExpr(const Expr &expr);

  llvm::Expected<Value> convertLiteral(const ELiteral &lit, Location loc);
  llvm::Expected<Value> convertVar(const EVar &var, Location loc);
  llvm::Expected<Value> convertBinop(const EBinop &binop, Location loc);
  llvm::Expected<Value> convertUnop(const EUnop &unop, Location loc);
  llvm::Expected<Value> convertCall(const ECall &call, Location loc);
  llvm::Expected<Value> convertSlice(const ESlice &slice, Location loc);
  llvm::Expected<Value> convertCond(const ECond &cond, Location loc);
  llvm::Expected<Value> convertATC(const EATC &atc, Location loc);
  llvm::Expected<Value> convertGetField(const EGetField &gf, Location loc);
  llvm::Expected<Value> convertGetFields(const EGetFields &gf, Location loc);
  llvm::Expected<Value> convertGetArray(const EGetArray &ga, Location loc);
  llvm::Expected<Value> convertGetEnumArray(const EGetEnumArray &ga,
                                            Location loc);
  llvm::Expected<Value> convertGetItem(const EGetItem &gi, Location loc);
  llvm::Expected<Value>
  convertGetCollectionFields(const EGetCollectionFields &gcf, Location loc);
  llvm::Expected<Value> convertRecord(const ERecord &rec, Location loc);
  llvm::Expected<Value> convertTuple(const ETuple &tup, Location loc);
  llvm::Expected<Value> convertArray(const EArray &arr, Location loc);
  llvm::Expected<Value> convertEnumArray(const EEnumArray &ea, Location loc);
  llvm::Expected<Value> convertArbitrary(const EArbitrary &arb, Location loc);
  llvm::Expected<Value> convertPattern(const EPattern &pat, Location loc);

  // L-expressions

  llvm::Expected<Value> convertLExpr(const LExpr &lexpr);

  llvm::Expected<Value> convertLEDiscard(Location loc);
  llvm::Expected<Value> convertLEVar(const LEVar &var, Location loc);
  llvm::Expected<Value> convertLESlice(const LESlice &slice, Location loc);
  llvm::Expected<Value> convertLESetArray(const LESetArray &sa, Location loc);
  llvm::Expected<Value> convertLESetEnumArray(const LESetEnumArray &sea,
                                              Location loc);
  llvm::Expected<Value> convertLESetField(const LESetField &sf, Location loc);
  llvm::Expected<Value> convertLESetFields(const LESetFields &sf, Location loc);
  llvm::Expected<Value>
  convertLESetCollectionFields(const LESetCollectionFields &scf, Location loc);
  llvm::Expected<Value> convertLEDestructuring(const LEDestructuring &dest,
                                               Location loc);

  // Statements

  LogicalResult convertStmt(const Stmt &stmt);

  LogicalResult convertSDecl(const SDecl &decl, Location loc);
  LogicalResult convertSAssign(const SAssign &assign, Location loc);
  LogicalResult convertSCall(const SCall &call, Location loc);
  LogicalResult convertSReturn(const SReturn &ret, Location loc);
  LogicalResult convertSCond(const SCond &cond, Location loc);
  LogicalResult convertSFor(const SFor &forStmt, Location loc);
  LogicalResult convertSWhile(const SWhile &whileStmt, Location loc);
  LogicalResult convertSRepeat(const SRepeat &repeat, Location loc);
  LogicalResult convertSAssert(const SAssert &assert, Location loc);
  LogicalResult convertSThrow(const SThrow &thr, Location loc);
  LogicalResult convertSTry(const STry &tryStmt, Location loc);
  LogicalResult convertSPrint(const SPrint &print, Location loc);
  LogicalResult convertSUnreachable(Location loc);

  // Types

  llvm::Expected<Type> convertType(const Ty &ty);
};

} // namespace

Location IRGen::loc(const Position &start, const Position &end) {
  if (start.filename.empty())
    return builder.getUnknownLoc();
  auto fileId = builder.getStringAttr(start.filename);
  return FileLineColLoc::get(fileId, start.line, start.col);
}

// Top-level

llvm::Expected<OwningOpRef<ModuleOp>> IRGen::convert(const AST &ast) {
  auto module = ModuleOp::create(builder.getUnknownLoc());
  builder.setInsertionPointToEnd(module.getBody());

  for (const auto &decl : ast) {
    if (failed(convertDecl(decl)))
      return llvm::make_error<llvm::StringError>(
          "failed to convert declaration",
          llvm::inconvertibleErrorCode());
  }

  return module;
}

LogicalResult IRGen::convertDecl(const Decl &decl) {
  auto location = loc(decl.posStart, decl.posEnd);

  return std::visit(
      [&](const auto &d) -> LogicalResult {
        using T = std::decay_t<decltype(d)>;
        if constexpr (std::is_same_v<T, Func>)
          return convertFunc(d, location);
        else if constexpr (std::is_same_v<T, GlobalStorage>)
          return convertGlobalStorage(d, location);
        else if constexpr (std::is_same_v<T, TypeDecl>)
          return convertTypeDecl(d, location);
        else if constexpr (std::is_same_v<T, Pragma>)
          return success();
        else
          return failure();
      },
      decl.desc);
}

LogicalResult IRGen::convertFunc(const Func &func, Location loc) {
  // TODO: Create func.func op.
  return success();
}

LogicalResult IRGen::convertGlobalStorage(const GlobalStorage &global,
                                          Location loc) {
  // TODO: Create var.global op.
  return success();
}

LogicalResult IRGen::convertTypeDecl(const TypeDecl &typeDecl, Location loc) {
  // TODO: Register type in type table.
  return success();
}

// Expressions

llvm::Expected<Value> IRGen::convertExpr(const Expr &expr) {
  auto location = loc(expr.posStart, expr.posEnd);

  return std::visit(
      [&](const auto &e) -> llvm::Expected<Value> {
        using T = std::decay_t<decltype(e)>;
        if constexpr (std::is_same_v<T, ELiteral>)
          return convertLiteral(e, location);
        else if constexpr (std::is_same_v<T, EVar>)
          return convertVar(e, location);
        else if constexpr (std::is_same_v<T, EBinop>)
          return convertBinop(e, location);
        else if constexpr (std::is_same_v<T, EUnop>)
          return convertUnop(e, location);
        else if constexpr (std::is_same_v<T, ECall>)
          return convertCall(e, location);
        else if constexpr (std::is_same_v<T, ESlice>)
          return convertSlice(e, location);
        else if constexpr (std::is_same_v<T, ECond>)
          return convertCond(e, location);
        else if constexpr (std::is_same_v<T, EATC>)
          return convertATC(e, location);
        else if constexpr (std::is_same_v<T, EGetField>)
          return convertGetField(e, location);
        else if constexpr (std::is_same_v<T, EGetFields>)
          return convertGetFields(e, location);
        else if constexpr (std::is_same_v<T, EGetArray>)
          return convertGetArray(e, location);
        else if constexpr (std::is_same_v<T, EGetEnumArray>)
          return convertGetEnumArray(e, location);
        else if constexpr (std::is_same_v<T, EGetItem>)
          return convertGetItem(e, location);
        else if constexpr (std::is_same_v<T, EGetCollectionFields>)
          return convertGetCollectionFields(e, location);
        else if constexpr (std::is_same_v<T, ERecord>)
          return convertRecord(e, location);
        else if constexpr (std::is_same_v<T, ETuple>)
          return convertTuple(e, location);
        else if constexpr (std::is_same_v<T, EArray>)
          return convertArray(e, location);
        else if constexpr (std::is_same_v<T, EEnumArray>)
          return convertEnumArray(e, location);
        else if constexpr (std::is_same_v<T, EArbitrary>)
          return convertArbitrary(e, location);
        else if constexpr (std::is_same_v<T, EPattern>)
          return convertPattern(e, location);
        else
          return llvm::make_error<llvm::StringError>(
              "unknown expression kind", llvm::inconvertibleErrorCode());
      },
      expr.desc);
}

llvm::Expected<Value> IRGen::convertLiteral(const ELiteral &lit, Location loc) {
  // TODO: Create constants (arith.constant for bitvectors, ap.constant for
  return llvm::make_error<llvm::StringError>("literal not yet implemented",
                                             llvm::inconvertibleErrorCode());
}

llvm::Expected<Value> IRGen::convertVar(const EVar &var, Location loc) {
  // TODO: Look up variable in symbol table, create var.local.read.
  return llvm::make_error<llvm::StringError>("var not yet implemented",
                                             llvm::inconvertibleErrorCode());
}

llvm::Expected<Value> IRGen::convertBinop(const EBinop &binop, Location loc) {
  // TODO: Dispatch on operand types and create appropriate comb/ap/dyn op.
  // bits+int desugaring happens here: convert int operand to bits first.
  return llvm::make_error<llvm::StringError>("binop not yet implemented",
                                             llvm::inconvertibleErrorCode());
}

llvm::Expected<Value> IRGen::convertUnop(const EUnop &unop, Location loc) {
  // TODO: Create comb.not/ap.negi/ap.negr ops.
  return llvm::make_error<llvm::StringError>("unop not yet implemented",
                                             llvm::inconvertibleErrorCode());
}

llvm::Expected<Value> IRGen::convertCall(const ECall &call, Location loc) {
  // TODO: Create func.call op.
  return llvm::make_error<llvm::StringError>("call not yet implemented",
                                             llvm::inconvertibleErrorCode());
}

llvm::Expected<Value> IRGen::convertSlice(const ESlice &slice, Location loc) {
  // TODO: Create comb.extract or dyn.extract ops.
  // Integer slicing desugaring happens here: convert int to bits first.
  return llvm::make_error<llvm::StringError>("slice not yet implemented",
                                             llvm::inconvertibleErrorCode());
}

llvm::Expected<Value> IRGen::convertCond(const ECond &cond, Location loc) {
  // TODO: Create scf.if op with yield.
  return llvm::make_error<llvm::StringError>("cond not yet implemented",
                                             llvm::inconvertibleErrorCode());
}

llvm::Expected<Value> IRGen::convertATC(const EATC &atc, Location loc) {
  // TODO: Create runtime constraint check (ap.constrain or similar).
  return llvm::make_error<llvm::StringError>("atc not yet implemented",
                                             llvm::inconvertibleErrorCode());
}

llvm::Expected<Value> IRGen::convertGetField(const EGetField &gf,
                                             Location loc) {
  // TODO: Create hw.struct_extract op.
  return llvm::make_error<llvm::StringError>("get_field not yet implemented",
                                             llvm::inconvertibleErrorCode());
}

llvm::Expected<Value> IRGen::convertGetFields(const EGetFields &gf,
                                              Location loc) {
  // TODO: Create hw.struct_extract ops for each field.
  return llvm::make_error<llvm::StringError>("get_fields not yet implemented",
                                             llvm::inconvertibleErrorCode());
}

llvm::Expected<Value> IRGen::convertGetArray(const EGetArray &ga,
                                             Location loc) {
  // TODO: Create hw.array_get op.
  return llvm::make_error<llvm::StringError>("get_array not yet implemented",
                                             llvm::inconvertibleErrorCode());
}

llvm::Expected<Value> IRGen::convertGetEnumArray(const EGetEnumArray &ga,
                                                 Location loc) {
  // TODO: Create hw.array_get with enum-to-index conversion.
  return llvm::make_error<llvm::StringError>(
      "get_enum_array not yet implemented", llvm::inconvertibleErrorCode());
}

llvm::Expected<Value> IRGen::convertGetItem(const EGetItem &gi, Location loc) {
  // TODO: Create hw.struct_extract with index-based field name.
  return llvm::make_error<llvm::StringError>("get_item not yet implemented",
                                             llvm::inconvertibleErrorCode());
}

llvm::Expected<Value>
IRGen::convertGetCollectionFields(const EGetCollectionFields &gcf,
                                  Location loc) {
  // TODO: Create var.global.read + hw.struct_extract.
  return llvm::make_error<llvm::StringError>(
      "get_collection_fields not yet implemented",
      llvm::inconvertibleErrorCode());
}

llvm::Expected<Value> IRGen::convertRecord(const ERecord &rec, Location loc) {
  // TODO: Create hw.struct_create op.
  return llvm::make_error<llvm::StringError>("record not yet implemented",
                                             llvm::inconvertibleErrorCode());
}

llvm::Expected<Value> IRGen::convertTuple(const ETuple &tup, Location loc) {
  // TODO: Create hw.struct_create op (tuples are structs).
  return llvm::make_error<llvm::StringError>("tuple not yet implemented",
                                             llvm::inconvertibleErrorCode());
}

llvm::Expected<Value> IRGen::convertArray(const EArray &arr, Location loc) {
  // TODO: Create hw.array_create op.
  return llvm::make_error<llvm::StringError>("array not yet implemented",
                                             llvm::inconvertibleErrorCode());
}

llvm::Expected<Value> IRGen::convertEnumArray(const EEnumArray &ea,
                                              Location loc) {
  // TODO: Create hw.array_create op.
  return llvm::make_error<llvm::StringError>("enum_array not yet implemented",
                                             llvm::inconvertibleErrorCode());
}

llvm::Expected<Value> IRGen::convertArbitrary(const EArbitrary &arb,
                                              Location loc) {
  // TODO: Create ap.arbitrary/dyn.arbitrary op.
  return llvm::make_error<llvm::StringError>("arbitrary not yet implemented",
                                             llvm::inconvertibleErrorCode());
}

llvm::Expected<Value> IRGen::convertPattern(const EPattern &pat, Location loc) {
  // TODO: Lower pattern match to comparison chains with cf.cond_br.
  return llvm::make_error<llvm::StringError>("pattern not yet implemented",
                                             llvm::inconvertibleErrorCode());
}

// L-expressions

llvm::Expected<Value> IRGen::convertLExpr(const LExpr &lexpr) {
  auto location = loc(lexpr.posStart, lexpr.posEnd);

  return std::visit(
      [&](const auto &le) -> llvm::Expected<Value> {
        using T = std::decay_t<decltype(le)>;
        if constexpr (std::is_same_v<T, LEDiscard>)
          return convertLEDiscard(location);
        else if constexpr (std::is_same_v<T, LEVar>)
          return convertLEVar(le, location);
        else if constexpr (std::is_same_v<T, LESlice>)
          return convertLESlice(le, location);
        else if constexpr (std::is_same_v<T, LESetArray>)
          return convertLESetArray(le, location);
        else if constexpr (std::is_same_v<T, LESetEnumArray>)
          return convertLESetEnumArray(le, location);
        else if constexpr (std::is_same_v<T, LESetField>)
          return convertLESetField(le, location);
        else if constexpr (std::is_same_v<T, LESetFields>)
          return convertLESetFields(le, location);
        else if constexpr (std::is_same_v<T, LESetCollectionFields>)
          return convertLESetCollectionFields(le, location);
        else if constexpr (std::is_same_v<T, LEDestructuring>)
          return convertLEDestructuring(le, location);
        else
          return llvm::make_error<llvm::StringError>(
              "unknown l-expression kind", llvm::inconvertibleErrorCode());
      },
      lexpr.desc);
}

llvm::Expected<Value> IRGen::convertLEDiscard(Location loc) {
  // TODO: Discard assignment target (no-op).
  return llvm::make_error<llvm::StringError>("le_discard not yet implemented",
                                             llvm::inconvertibleErrorCode());
}

llvm::Expected<Value> IRGen::convertLEVar(const LEVar &var, Location loc) {
  // Look up the ref value in the symbol table. LEVar doesn't create an op;
  // the ref SSA value from var.local is used directly.
  auto it = symbolTable.lookup(var.name);
  if (!it)
    return llvm::make_error<llvm::StringError>(
        "undefined variable '" + var.name + "'",
        llvm::inconvertibleErrorCode());
  return it;
}

llvm::Expected<Value> IRGen::convertLESlice(const LESlice &slice,
                                            Location loc) {
  // TODO: Read-modify-write with comb.extract + comb.concat.
  return llvm::make_error<llvm::StringError>("le_slice not yet implemented",
                                             llvm::inconvertibleErrorCode());
}

llvm::Expected<Value> IRGen::convertLESetArray(const LESetArray &sa,
                                               Location loc) {
  // TODO: Read-modify-write with hw.array_inject.
  return llvm::make_error<llvm::StringError>("le_set_array not yet implemented",
                                             llvm::inconvertibleErrorCode());
}

llvm::Expected<Value> IRGen::convertLESetEnumArray(const LESetEnumArray &sea,
                                                   Location loc) {
  // TODO: Read-modify-write with hw.array_inject + enum-to-index.
  return llvm::make_error<llvm::StringError>(
      "le_set_enum_array not yet implemented", llvm::inconvertibleErrorCode());
}

llvm::Expected<Value> IRGen::convertLESetField(const LESetField &sf,
                                               Location loc) {
  // TODO: Read-modify-write with hw.struct_inject.
  return llvm::make_error<llvm::StringError>("le_set_field not yet implemented",
                                             llvm::inconvertibleErrorCode());
}

llvm::Expected<Value> IRGen::convertLESetFields(const LESetFields &sf,
                                                Location loc) {
  // TODO: Read-modify-write with hw.struct_inject for each field.
  return llvm::make_error<llvm::StringError>(
      "le_set_fields not yet implemented", llvm::inconvertibleErrorCode());
}

llvm::Expected<Value> IRGen::convertLESetCollectionFields(
    const LESetCollectionFields &scf, Location loc) {
  // TODO: Read-modify-write with var.global.read/write + hw.struct_inject.
  return llvm::make_error<llvm::StringError>(
      "le_set_collection_fields not yet implemented",
      llvm::inconvertibleErrorCode());
}

llvm::Expected<Value>
IRGen::convertLEDestructuring(const LEDestructuring &dest, Location loc) {
  // TODO: Destructure tuple via hw.struct_extract for each element.
  return llvm::make_error<llvm::StringError>(
      "le_destructuring not yet implemented", llvm::inconvertibleErrorCode());
}

// Statements

LogicalResult IRGen::convertStmt(const Stmt &stmt) {
  auto location = loc(stmt.posStart, stmt.posEnd);

  return std::visit(
      [&](const auto &s) -> LogicalResult {
        using T = std::decay_t<decltype(s)>;
        if constexpr (std::is_same_v<T, SPass>)
          return success();
        else if constexpr (std::is_same_v<T, SSeq>)
          return success(succeeded(convertStmt(*s.s1)) &&
                         succeeded(convertStmt(*s.s2)));
        else if constexpr (std::is_same_v<T, SDecl>)
          return convertSDecl(s, location);
        else if constexpr (std::is_same_v<T, SAssign>)
          return convertSAssign(s, location);
        else if constexpr (std::is_same_v<T, SCall>)
          return convertSCall(s, location);
        else if constexpr (std::is_same_v<T, SReturn>)
          return convertSReturn(s, location);
        else if constexpr (std::is_same_v<T, SCond>)
          return convertSCond(s, location);
        else if constexpr (std::is_same_v<T, SAssert>)
          return convertSAssert(s, location);
        else if constexpr (std::is_same_v<T, SFor>)
          return convertSFor(s, location);
        else if constexpr (std::is_same_v<T, SWhile>)
          return convertSWhile(s, location);
        else if constexpr (std::is_same_v<T, SRepeat>)
          return convertSRepeat(s, location);
        else if constexpr (std::is_same_v<T, SThrow>)
          return convertSThrow(s, location);
        else if constexpr (std::is_same_v<T, STry>)
          return convertSTry(s, location);
        else if constexpr (std::is_same_v<T, SPrint>)
          return convertSPrint(s, location);
        else if constexpr (std::is_same_v<T, SUnreachable>)
          return convertSUnreachable(location);
        else if constexpr (std::is_same_v<T, SPragma>)
          return success();
        else
          return failure();
      },
      stmt.desc);
}

LogicalResult IRGen::convertSDecl(const SDecl &decl, Location loc) {
  // TODO: Create var.local op, bind result ref in symbol table.
  return success();
}

LogicalResult IRGen::convertSAssign(const SAssign &assign, Location loc) {
  // TODO: Convert l-expression via convertLExpr, convert rhs via convertExpr,
  // create var.local.write op.
  return success();
}

LogicalResult IRGen::convertSCall(const SCall &call, Location loc) {
  // TODO: Create func.call op (procedure call).
  return success();
}

LogicalResult IRGen::convertSReturn(const SReturn &ret, Location loc) {
  // TODO: Create func.return op.
  return success();
}

LogicalResult IRGen::convertSCond(const SCond &cond, Location loc) {
  // TODO: Create cf.cond_br/cf.br for if/else.
  return success();
}

LogicalResult IRGen::convertSFor(const SFor &forStmt, Location loc) {
  // TODO: Create cf.br loop structure for for-loop.
  return success();
}

LogicalResult IRGen::convertSWhile(const SWhile &whileStmt, Location loc) {
  // TODO: Create cf.br loop structure for while-loop.
  return success();
}

LogicalResult IRGen::convertSRepeat(const SRepeat &repeat, Location loc) {
  // TODO: Create cf.br loop structure for repeat-until.
  return success();
}

LogicalResult IRGen::convertSAssert(const SAssert &assert, Location loc) {
  // TODO: Create runtime assertion (func.call to assert runtime).
  return success();
}

LogicalResult IRGen::convertSThrow(const SThrow &thr, Location loc) {
  // TODO: Create ecf.throw op.
  return success();
}

LogicalResult IRGen::convertSTry(const STry &tryStmt, Location loc) {
  // TODO: Create ecf.try op with catch/otherwise regions.
  return success();
}

LogicalResult IRGen::convertSPrint(const SPrint &print, Location loc) {
  // TODO: Create print calls (func.call to print runtime).
  return success();
}

LogicalResult IRGen::convertSUnreachable(Location loc) {
  // TODO: Create unreachable (e.g., func.call to abort).
  return success();
}

// Types

llvm::Expected<Type> IRGen::convertType(const Ty &ty) {
  return std::visit(
      [&](const auto &t) -> llvm::Expected<Type> {
        using T = std::decay_t<decltype(t)>;
        if constexpr (std::is_same_v<T, TBool>)
          return builder.getI1Type();
        // TODO: TInt -> !ap.int, TReal -> !ap.real, TBits -> iN or !dyn.bits,
        // TEnum -> iN, TTuple/TRecord -> !hw.struct, TArray -> !hw.array,
        // TException -> !hw.struct, TCollection -> !hw.struct, TNamed -> resolve
        return llvm::make_error<llvm::StringError>(
            "type conversion not yet implemented",
            llvm::inconvertibleErrorCode());
      },
      ty.desc);
}

// Public API

llvm::Expected<OwningOpRef<mlir::ModuleOp>>
slkit::convertASTToMLIR(MLIRContext &ctx, const ast::AST &ast) {
  IRGen irgen(ctx);
  return irgen.convert(ast);
}
