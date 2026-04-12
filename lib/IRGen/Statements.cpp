#include "IRGenInternals.h"

using namespace slkit;
using namespace slkit::ast;
using namespace mlir;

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
        else if constexpr (std::is_same_v<T, SPrint>) {
          emitWarning(location) << "print statement not yet supported";
          return success();
        } else if constexpr (std::is_same_v<T, SUnreachable>) {
          emitWarning(location) << "unreachable statement not yet supported";
          return success();
        } else if constexpr (std::is_same_v<T, SPragma>)
          return success();
        else
          return failure();
      },
      stmt.desc);
}

LogicalResult IRGen::convertSDecl(const SDecl &decl, Location loc) {
  // TODO: For var: evaluate init (or emit base value), create var.local,
  // bind ref in symbol table.
  // For let: evaluate init, bind SSA value directly in symbol table.
  // For tuple destructuring (LDITuple): hw.struct_extract each element.
  return success();
}

LogicalResult IRGen::convertSAssign(const SAssign &assign, Location loc) {
  auto rhsOrErr = convertExpr(*assign.expr);
  if (!rhsOrErr) {
    llvm::consumeError(rhsOrErr.takeError());
    return failure();
  }
  return convertAssign(*assign.lexpr, *rhsOrErr, loc);
}

LogicalResult IRGen::convertSCall(const SCall &call, Location loc) {
  // TODO: Convert arguments, prepend type parameters, emit func.call.
  return success();
}

LogicalResult IRGen::convertSReturn(const SReturn &ret, Location loc) {
  // TODO: Evaluate return value (if any), emit func.return.
  return success();
}

LogicalResult IRGen::convertSCond(const SCond &cond, Location loc) {
  // TODO: Evaluate condition, emit cf.cond_br to then/else blocks.
  // Both branches emit their statements and cf.br to a merge block.
  // For elsif chains (nested SCond in else), chain the blocks.
  return success();
}

LogicalResult IRGen::convertSFor(const SFor &forStmt, Location loc) {
  // TODO: Evaluate start/end, create header/body/exit blocks.
  // Header: compare index to end, cf.cond_br.
  // Body: convert body statements, increment index, cf.br to header.
  // Loop index is an immutable block argument (not a var.local).
  return success();
}

LogicalResult IRGen::convertSWhile(const SWhile &whileStmt, Location loc) {
  // TODO: Create header/body/exit blocks.
  // Header: evaluate condition, cf.cond_br.
  // Body: convert body statements, cf.br to header.
  return success();
}

LogicalResult IRGen::convertSRepeat(const SRepeat &repeat, Location loc) {
  // TODO: Create body/exit blocks.
  // Body: convert body statements, evaluate condition, cf.cond_br to exit/body.
  return success();
}

LogicalResult IRGen::convertSAssert(const SAssert &assert, Location loc) {
  emitWarning(loc) << "assert statement not yet supported";
  return success();
}

LogicalResult IRGen::convertSThrow(const SThrow &thr, Location loc) {
  // TODO: Evaluate exception expression, emit ecf.throw @ExcType(%payload).
  return success();
}

LogicalResult IRGen::convertSTry(const STry &tryStmt, Location loc) {
  // TODO: Emit ecf.try with body region.
  // For each catcher: create catch region with block argument for payload.
  // For otherwise: create otherwise region.
  return success();
}
