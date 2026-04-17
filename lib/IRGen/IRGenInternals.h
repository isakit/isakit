#ifndef SLKIT_IRGEN_IRGENINTERNALS_H
#define SLKIT_IRGEN_IRGENINTERNALS_H

#include "slkit/Frontend/AST.h"
#include "slkit/Dialect/AP/APDialect.h"
#include "slkit/Dialect/AP/APOps.h"
#include "slkit/Dialect/AP/APTypes.h"
#include "slkit/Dialect/ECF/ECFDialect.h"
#include "slkit/Dialect/ECF/ECFOps.h"
#include "slkit/Dialect/Var/VarDialect.h"
#include "slkit/Dialect/Var/VarOps.h"
#include "slkit/Dialect/Var/VarTypes.h"
#include "circt/Dialect/Comb/CombOps.h"
#include "circt/Dialect/HW/HWOps.h"
#include "mlir/Dialect/Arith/IR/Arith.h"
#include "mlir/Dialect/ControlFlow/IR/ControlFlowOps.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "mlir/Dialect/Math/IR/Math.h"
#include "mlir/Dialect/SCF/IR/SCF.h"
#include "mlir/IR/Builders.h"
#include "mlir/IR/BuiltinOps.h"
#include "mlir/IR/Location.h"
#include "llvm/ADT/ScopedHashTable.h"
#include "llvm/ADT/StringMap.h"
#include "llvm/ADT/StringSet.h"
#include "llvm/Support/Error.h"

namespace slkit {

class IRGen {
public:
  IRGen(mlir::MLIRContext &ctx) : builder(&ctx) {}

  llvm::Expected<mlir::OwningOpRef<mlir::ModuleOp>> convert(const ast::AST &ast);

private:
  mlir::OpBuilder builder;

  // Variable name -> SSA value (for let) or !var.ref<T> (for var).
  using SymbolTable = llvm::ScopedHashTable<llvm::StringRef, mlir::Value>;
  using SymbolScope = llvm::ScopedHashTableScope<llvm::StringRef, mlir::Value>;
  SymbolTable symbolTable;

  // ASL type name -> resolved MLIR type.
  llvm::StringMap<mlir::Type> typeTable;

  // Enum type name -> list of label names.
  llvm::StringMap<llvm::SmallVector<mlir::StringAttr>> enumTable;

  // Global variable name -> MLIR type.
  llvm::StringMap<mlir::Type> globalTypes;

  // Type parameter names for the current function being converted.
  llvm::StringSet<> typeParams;

  // Bitfield layout: type name -> list of (field_name, lo_bit, width).
  llvm::StringMap<llvm::SmallVector<std::tuple<std::string, int, int>>>
      bitfieldTable;

  // Function name -> MLIR FunctionType signature.
  llvm::StringMap<mlir::FunctionType> funcSignatures;

  // Function name -> type parameter names.
  llvm::StringMap<llvm::SmallVector<std::string>> funcTypeParamNames;

  // Enum label name -> (enum type name, label index).
  llvm::StringMap<std::pair<std::string, unsigned>> labelTable;

  // The current function's return type (for return statements).
  mlir::FunctionType currentFuncType;

  // The current function's ASL return type (for emitting return constraints).
  const ast::Ty *currentReturnASTType = nullptr;

  mlir::Location loc(const ast::Position &start, const ast::Position &end);

  // Try to evaluate a width expression as a compile-time constant.
  std::optional<int64_t> tryEvalConstWidth(const ast::Expr &expr);

  // Check if an expression references any type parameter.
  bool refsTypeParam(const ast::Expr &expr);

  // First pass: register types, globals, and function signatures (Types.cpp)

  mlir::LogicalResult registerDecls(const ast::AST &ast);
  mlir::LogicalResult registerTypeDecl(const ast::TypeDecl &typeDecl);
  mlir::LogicalResult registerGlobal(const ast::GlobalStorage &global);
  mlir::LogicalResult registerFunc(const ast::Func &func);

  // Top-level declarations (IRGen.cpp)

  mlir::LogicalResult convertDecl(const ast::Decl &decl);
  mlir::LogicalResult convertFunc(const ast::Func &func, mlir::Location loc);
  mlir::LogicalResult convertGlobalStorage(const ast::GlobalStorage &global,
                                           mlir::Location loc);

  // Expressions (Expressions.cpp)

  llvm::Expected<mlir::Value> convertExpr(const ast::Expr &expr);
  llvm::Expected<mlir::Value> convertLiteral(const ast::ELiteral &lit,
                                             mlir::Location loc);
  llvm::Expected<mlir::Value> convertVar(const ast::EVar &var,
                                         mlir::Location loc);
  llvm::Expected<mlir::Value> convertBinop(const ast::EBinop &binop,
                                           mlir::Location loc);
  llvm::Expected<mlir::Value> convertUnop(const ast::EUnop &unop,
                                          mlir::Location loc);
  llvm::Expected<mlir::Value> convertCall(const ast::ECall &call,
                                          mlir::Location loc);
  llvm::Expected<mlir::Value> convertSlice(const ast::ESlice &slice,
                                           mlir::Location loc);
  llvm::Expected<mlir::Value> convertCond(const ast::ECond &cond,
                                          mlir::Location loc);
  llvm::Expected<mlir::Value> convertATC(const ast::EATC &atc,
                                         mlir::Location loc);
  llvm::Expected<mlir::Value> convertGetField(const ast::EGetField &gf,
                                              mlir::Location loc);
  llvm::Expected<mlir::Value> convertGetFields(const ast::EGetFields &gf,
                                               mlir::Location loc);
  llvm::Expected<mlir::Value> convertGetArray(const ast::EGetArray &ga,
                                              mlir::Location loc);
  llvm::Expected<mlir::Value> convertGetEnumArray(const ast::EGetEnumArray &ga,
                                                  mlir::Location loc);
  llvm::Expected<mlir::Value> convertGetItem(const ast::EGetItem &gi,
                                             mlir::Location loc);
  llvm::Expected<mlir::Value>
  convertGetCollectionFields(const ast::EGetCollectionFields &gcf,
                             mlir::Location loc);
  llvm::Expected<mlir::Value> convertRecord(const ast::ERecord &rec,
                                            mlir::Location loc);
  llvm::Expected<mlir::Value> convertTuple(const ast::ETuple &tup,
                                           mlir::Location loc);
  llvm::Expected<mlir::Value> convertArray(const ast::EArray &arr,
                                           mlir::Location loc);
  llvm::Expected<mlir::Value> convertEnumArray(const ast::EEnumArray &ea,
                                               mlir::Location loc);
  llvm::Expected<mlir::Value> convertArbitrary(const ast::EArbitrary &arb,
                                               mlir::Location loc);
  llvm::Expected<mlir::Value> convertPattern(const ast::EPattern &pat,
                                             mlir::Location loc);
  llvm::Expected<mlir::Value> evaluatePattern(const ast::Pattern &pat,
                                              mlir::Value matchVal,
                                              mlir::Location loc);

  // L-expression assignment (LExpressions.cpp)

  mlir::LogicalResult convertAssign(const ast::LExpr &lexpr, mlir::Value rhs,
                                    mlir::Location loc);
  llvm::Expected<mlir::Value> convertLExprToValue(const ast::LExpr &lexpr,
                                                  mlir::Location loc);

  // Statements (Statements.cpp)

  mlir::LogicalResult convertStmt(const ast::Stmt &stmt);

  mlir::LogicalResult convertSDecl(const ast::SDecl &decl, mlir::Location loc);
  mlir::LogicalResult convertSAssign(const ast::SAssign &assign,
                                     mlir::Location loc);
  mlir::LogicalResult convertSCall(const ast::SCall &call, mlir::Location loc);
  mlir::LogicalResult convertSReturn(const ast::SReturn &ret,
                                     mlir::Location loc);
  mlir::LogicalResult convertSCond(const ast::SCond &cond, mlir::Location loc);
  mlir::LogicalResult convertSFor(const ast::SFor &forStmt,
                                  mlir::Location loc);
  mlir::LogicalResult convertSWhile(const ast::SWhile &whileStmt,
                                    mlir::Location loc);
  mlir::LogicalResult convertSRepeat(const ast::SRepeat &repeat,
                                     mlir::Location loc);
  mlir::LogicalResult convertSAssert(const ast::SAssert &assert,
                                     mlir::Location loc);
  mlir::LogicalResult convertSThrow(const ast::SThrow &thr,
                                    mlir::Location loc);
  mlir::LogicalResult convertSTry(const ast::STry &tryStmt,
                                  mlir::Location loc);

  // Types (Types.cpp)

  llvm::Expected<mlir::Type> convertType(const ast::Ty &ty);
  mlir::Value emitBaseValue(mlir::Type ty, mlir::Location loc,
                            mlir::Value dynWidth = nullptr);

  // Coerce a value to a target type, handling ap.bits<->static and struct field
  // conversions recursively.
  mlir::Value coerceValue(mlir::Value val, mlir::Type targetTy,
                          mlir::Location loc);

  // Emit ap.constrain or ap.bits.constrain based on the ASL type.
  // Returns the constrained value, or the original value if no constraint
  // could be emitted.
  mlir::Value emitConstraint(mlir::Value val, const ast::Ty &astTy,
                             mlir::Location loc);
};

} // namespace slkit

#endif // SLKIT_IRGEN_IRGENINTERNALS_H
