//===- Declarations.cpp - ASL declaration conversion ------------*- C++ -*-===//
//
// Converts ASL top-level declarations to MLIR ops.
//
//===----------------------------------------------------------------------===//

#include "IRGenInternals.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "llvm/ADT/ScopeExit.h"

using namespace aslkit;
using namespace aslkit::ast;
using namespace mlir;

LogicalResult Context::registerTypes(const ast::AST &ast) {
  for (const auto &decl : ast) {
    if (const auto *td = std::get_if<TypeDecl>(&decl.desc)) {
      typeDeclTable[td->name] = td;
      if (const auto *e = std::get_if<TEnum>(&td->ty->desc)) {
        llvm::SmallVector<std::string> labels(e->labels.begin(),
                                              e->labels.end());
        enumLabels[td->name] = std::move(labels);
      }
    }
    if (const auto *func = std::get_if<Func>(&decl.desc))
      funcTable[func->name] = func;
    if (const auto *gs = std::get_if<GlobalStorage>(&decl.desc)) {
      if (gs->ty) {
        // Inline collections on globals: synthesize a uniquely-named
        // record type to avoid bare TCollection errors.
        if (const auto *col = std::get_if<TCollection>(&(*gs->ty)->desc)) {
          auto fields = convertFields(col->fields);
          if (fields) {
            std::string typeName = "__collection_" + gs->name + "_" +
                                   std::to_string(anonTypeCounter++);
            auto recTy = asl::RecordType::get(mlirCtx, typeName, *fields);
            typeTable[typeName] = recTy;
            globalTypes[gs->name] = recTy;
          }
          continue;
        }
        auto ty = convertType(**gs->ty);
        if (ty)
          globalTypes[gs->name] = ty;
      }
    }
  }
  return success();
}

LogicalResult Context::convertDecls(const ast::AST &ast) {
  bool anyFailed = false;
  for (auto it = ast.rbegin(); it != ast.rend(); ++it) {
    if (failed(convertDecl(*it)))
      anyFailed = true;
  }
  return anyFailed ? failure() : success();
}

LogicalResult Context::convertDecl(const Decl &decl) {
  Location declLoc = loc(decl.posStart);
  if (const auto *func = std::get_if<Func>(&decl.desc))
    return convertFunc(*func, declLoc);
  if (std::holds_alternative<GlobalStorage>(decl.desc))
    return success(); // registered in first pass
  if (const auto *td = std::get_if<TypeDecl>(&decl.desc))
    return convertTypeDecl(*td, declLoc);
  if (std::holds_alternative<Pragma>(decl.desc))
    return success(); // pragmas ignored for now
  return success();
}

LogicalResult Context::convertFunc(const Func &func, Location loc,
                                   StringRef nameOverride,
                                   const ParamBindings &params,
                                   ArrayRef<std::string> dynParams) {
  // Skip generic functions unless we're instantiating with concrete params
  // or dynamic params.
  if (!func.parameters.empty() && params.empty() && dynParams.empty())
    return success();

  // Skip functions already emitted (may have been lazily compiled by a caller).
  StringRef funcName =
      nameOverride.empty() ? StringRef(func.name) : nameOverride;
  if (module.lookupSymbol<mlir::func::FuncOp>(funcName))
    return success();

  bool isDynamic = !dynParams.empty();

  // Convert argument types. For dynamic instances, prepend !asl.int args
  // for each runtime type parameter.
  SmallVector<Type> argTypes;
  if (isDynamic) {
    for (size_t i = 0; i < dynParams.size(); i++)
      argTypes.push_back(asl::IntType::get(mlirCtx));
  }
  for (const auto &[name, ty] : func.args) {
    auto t = convertType(*ty, params);
    if (!t) {
      emitError(loc) << "in function '" << funcName << "'";
      return failure();
    }
    argTypes.push_back(t);
  }

  // Convert return type. Tuples become multiple results.
  SmallVector<Type> resultTypes;
  if (func.returnType) {
    auto retTy = convertType(**func.returnType, params);
    if (!retTy) {
      emitError(loc) << "in function '" << funcName << "'";
      return failure();
    }
    if (auto tup = mlir::dyn_cast<asl::TupleType>(retTy)) {
      resultTypes.append(tup.getTypes().begin(), tup.getTypes().end());
    } else {
      resultTypes.push_back(retTy);
    }
  }

  // Create function type and op.
  auto funcType = FunctionType::get(mlirCtx, argTypes, resultTypes);
  auto savedIP = builder.saveInsertionPoint();
  builder.setInsertionPointToEnd(module.getBody());
  auto funcOp = func::FuncOp::create(builder, loc, funcName, funcType);
  funcOp.setPrivate();
  builder.restoreInsertionPoint(savedIP);

  // Primitives have no body.
  if (std::holds_alternative<SubprogramBodyPrimitive>(func.body))
    return success();

  // Create entry block with arguments.
  auto &entryBlock = *funcOp.addEntryBlock();
  builder.setInsertionPointToStart(&entryBlock);

  // Bind argument names and set parameter bindings.
  ValueScope scope(valueSymbols);
  auto savedParams = std::move(currentParams);
  auto savedDynParams = std::move(dynParamValues);
  currentParams = params;
  dynParamValues.clear();

  // For dynamic instances, bind runtime parameter values from the
  // prepended arguments.
  unsigned argOffset = 0;
  if (isDynamic) {
    for (size_t i = 0; i < dynParams.size(); i++) {
      dynParamValues[dynParams[i]] = entryBlock.getArgument(i);
    }
    argOffset = dynParams.size();
  }

  for (size_t i = 0; i < func.args.size(); i++)
    valueSymbols.insert(func.args[i].first,
                        entryBlock.getArgument(argOffset + i));

  // Convert the body.
  const auto &bodyASL = std::get<SubprogramBodyASL>(func.body);
  if (failed(convertStmt(*bodyASL.body))) {
    emitError(loc) << "in function '" << funcName << "'";
    currentParams = std::move(savedParams);
    dynParamValues = std::move(savedDynParams);
    return failure();
  }

  // Erase unreachable trailing blocks (e.g. merge blocks after all
  // branches return).
  while (funcOp.getBody().getBlocks().size() > 1) {
    auto &last = funcOp.getBody().back();
    if (!last.hasNoPredecessors())
      break;
    last.erase();
  }

  // Add implicit void return for procedures.
  auto &lastBlock = funcOp.getBody().back();
  if (lastBlock.empty() || !lastBlock.back().hasTrait<OpTrait::IsTerminator>())
    func::ReturnOp::create(builder, loc, ValueRange{});

  currentParams = std::move(savedParams);
  dynParamValues = std::move(savedDynParams);
  return success();
}

LogicalResult Context::convertTypeDecl(const TypeDecl &td, Location loc) {
  // TODO: implement type declaration conversion.
  //
  // Most type declarations are already handled in registerTypes().
  // Here we may need to emit type definitions for records/exceptions
  // if the dialect requires explicit type declaration ops.
  return success();
}
