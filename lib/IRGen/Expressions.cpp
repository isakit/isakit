#include "IRGenInternals.h"

using namespace slkit;
using namespace slkit::ast;
using namespace mlir;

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
  // TODO: Dispatch on literal kind:
  // - LitInt: ap.constant
  // - LitBool: arith.constant
  // - LitReal: ap.rconstant (parse "num/den" format)
  // - LitBitVector: arith.constant with iN type
  // - LitString: unsupported, emit warning
  // - LitLabel: arith.constant with enum index
  return llvm::make_error<llvm::StringError>("literal not yet implemented",
                                             llvm::inconvertibleErrorCode());
}

llvm::Expected<Value> IRGen::convertVar(const EVar &var, Location loc) {
  // Look up in symbol table. If it's a var.local ref, emit var.local.read.
  // If it's a let binding, return the SSA value directly.
  // If it's a global, emit var.global.read.
  auto it = symbolTable.lookup(var.name);
  if (!it)
    return llvm::make_error<llvm::StringError>(
        "undefined variable '" + var.name + "'",
        llvm::inconvertibleErrorCode());
  // TODO: Check if it's a ref (var) or direct SSA (let) and emit read if needed.
  return it;
}

llvm::Expected<Value> IRGen::convertBinop(const EBinop &binop, Location loc) {
  // TODO: Evaluate lhs and rhs, dispatch on operand types:
  // - bits + bits: comb.add/sub/mul/and/or/xor
  // - int + int: ap.addi/subi/muli/floordivi/modi/powi/shli/shri
  // - real + real: ap.addr/subr/mulr/divr
  // - bits + int (mixed): desugar with ap.trunci then comb op
  // - int * real (mixed): ap.int_to_real then ap.mulr
  // - boolean: short-circuit via scf.if for &&/||/==>; arith.cmpi for <=>
  // - comparison: ap.cmpi/ap.cmpr/comb.icmp depending on type
  // - concat: comb.concat
  return llvm::make_error<llvm::StringError>("binop not yet implemented",
                                             llvm::inconvertibleErrorCode());
}

llvm::Expected<Value> IRGen::convertUnop(const EUnop &unop, Location loc) {
  // TODO: Evaluate operand, dispatch:
  // - BNOT: arith.xori %x, true
  // - NEG (int): ap.negi; (real): ap.negr
  // - NOT (bits): comb.xor %x, all_ones
  return llvm::make_error<llvm::StringError>("unop not yet implemented",
                                             llvm::inconvertibleErrorCode());
}

llvm::Expected<Value> IRGen::convertCall(const ECall &call, Location loc) {
  // TODO: Convert arguments, prepend type parameters as !ap.int values.
  // Insert dyn.from_static/dyn.to_static at boundaries for parameterized fns.
  // Emit func.call.
  return llvm::make_error<llvm::StringError>("call not yet implemented",
                                             llvm::inconvertibleErrorCode());
}

llvm::Expected<Value> IRGen::convertSlice(const ESlice &slice, Location loc) {
  // TODO: Evaluate base expression.
  // Static slices: comb.extract (single/range/length).
  // Multiple slices: extract each, comb.concat MSB-first.
  // Dynamic slices: dyn.extract.
  // Integer slicing: dyn.from_int then dyn.extract.
  return llvm::make_error<llvm::StringError>("slice not yet implemented",
                                             llvm::inconvertibleErrorCode());
}

llvm::Expected<Value> IRGen::convertCond(const ECond &cond, Location loc) {
  // TODO: Emit scf.if with scf.yield for both branches.
  return llvm::make_error<llvm::StringError>("cond not yet implemented",
                                             llvm::inconvertibleErrorCode());
}

llvm::Expected<Value> IRGen::convertATC(const EATC &atc, Location loc) {
  // TODO: Deferred. For integer constraints: ap.constrain.
  // For bitvector width: runtime dyn.width assertion.
  return llvm::make_error<llvm::StringError>("atc not yet implemented",
                                             llvm::inconvertibleErrorCode());
}

llvm::Expected<Value> IRGen::convertGetField(const EGetField &gf,
                                             Location loc) {
  // TODO: Evaluate base, emit hw.struct_extract.
  // For bitvector bitfields, resolve to comb.extract at known bit position.
  return llvm::make_error<llvm::StringError>("get_field not yet implemented",
                                             llvm::inconvertibleErrorCode());
}

llvm::Expected<Value> IRGen::convertGetFields(const EGetFields &gf,
                                              Location loc) {
  // TODO: Extract each field, comb.concat the results.
  return llvm::make_error<llvm::StringError>("get_fields not yet implemented",
                                             llvm::inconvertibleErrorCode());
}

llvm::Expected<Value> IRGen::convertGetArray(const EGetArray &ga,
                                             Location loc) {
  // TODO: Evaluate base and index, emit hw.array_get.
  return llvm::make_error<llvm::StringError>("get_array not yet implemented",
                                             llvm::inconvertibleErrorCode());
}

llvm::Expected<Value> IRGen::convertGetEnumArray(const EGetEnumArray &ga,
                                                 Location loc) {
  // TODO: Evaluate base and key, convert enum to integer index, hw.array_get.
  return llvm::make_error<llvm::StringError>(
      "get_enum_array not yet implemented", llvm::inconvertibleErrorCode());
}

llvm::Expected<Value> IRGen::convertGetItem(const EGetItem &gi, Location loc) {
  // TODO: Evaluate base, hw.struct_extract with numeric field name.
  return llvm::make_error<llvm::StringError>("get_item not yet implemented",
                                             llvm::inconvertibleErrorCode());
}

llvm::Expected<Value>
IRGen::convertGetCollectionFields(const EGetCollectionFields &gcf,
                                  Location loc) {
  // TODO: var.global.read @collection, then hw.struct_extract for each field.
  return llvm::make_error<llvm::StringError>(
      "get_collection_fields not yet implemented",
      llvm::inconvertibleErrorCode());
}

llvm::Expected<Value> IRGen::convertRecord(const ERecord &rec, Location loc) {
  // TODO: Evaluate each field value, emit hw.struct_create.
  return llvm::make_error<llvm::StringError>("record not yet implemented",
                                             llvm::inconvertibleErrorCode());
}

llvm::Expected<Value> IRGen::convertTuple(const ETuple &tup, Location loc) {
  // TODO: Evaluate each element, emit hw.struct_create with numeric field names.
  return llvm::make_error<llvm::StringError>("tuple not yet implemented",
                                             llvm::inconvertibleErrorCode());
}

llvm::Expected<Value> IRGen::convertArray(const EArray &arr, Location loc) {
  // TODO: Evaluate value and length, emit hw.array_create with repeated value.
  return llvm::make_error<llvm::StringError>("array not yet implemented",
                                             llvm::inconvertibleErrorCode());
}

llvm::Expected<Value> IRGen::convertEnumArray(const EEnumArray &ea,
                                              Location loc) {
  // TODO: Evaluate value, emit hw.array_create sized by enum label count.
  return llvm::make_error<llvm::StringError>("enum_array not yet implemented",
                                             llvm::inconvertibleErrorCode());
}

llvm::Expected<Value> IRGen::convertArbitrary(const EArbitrary &arb,
                                              Location loc) {
  // TODO: Dispatch on type:
  // - integer: ap.arbitrary
  // - real: ap.rarbitrary
  // - bits(N) static: dyn.arbitrary : iN
  // - bits(N) dynamic: dyn.arbitrary %width
  // - boolean: dyn.arbitrary : i1
  return llvm::make_error<llvm::StringError>("arbitrary not yet implemented",
                                             llvm::inconvertibleErrorCode());
}

llvm::Expected<Value> IRGen::convertPattern(const EPattern &pat, Location loc) {
  // TODO: Evaluate matched expression, then lower pattern tree:
  // - PatAll: arith.constant true
  // - PatSingle: ap.cmpi eq / comb.icmp eq
  // - PatMask: comb.and + comb.icmp eq
  // - PatGeq/PatLeq: ap.cmpi ge/le
  // - PatRange: ap.cmpi ge + ap.cmpi le + arith.andi
  // - PatAny: arith.ori over sub-patterns
  // - PatNot: arith.xori result, true
  // - PatTuple: check each element, arith.andi all results
  return llvm::make_error<llvm::StringError>("pattern not yet implemented",
                                             llvm::inconvertibleErrorCode());
}
