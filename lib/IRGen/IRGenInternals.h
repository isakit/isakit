#ifndef SLKIT_IRGEN_IRGENINTERNALS_H
#define SLKIT_IRGEN_IRGENINTERNALS_H

#include "slkit/Frontend/AST.h"
#include "mlir/IR/Builders.h"
#include "mlir/IR/BuiltinOps.h"
#include "mlir/IR/Location.h"
#include "llvm/ADT/ScopedHashTable.h"
#include "llvm/ADT/StringMap.h"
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

  mlir::Location loc(const ast::Position &start, const ast::Position &end);

  // First pass: register types and globals (Types.cpp)

  mlir::LogicalResult registerDecls(const ast::AST &ast);
  mlir::LogicalResult registerTypeDecl(const ast::TypeDecl &typeDecl);
  mlir::LogicalResult registerGlobal(const ast::GlobalStorage &global);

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
  mlir::Value emitBaseValue(mlir::Type ty, mlir::Location loc);
};

} // namespace slkit

#endif // SLKIT_IRGEN_IRGENINTERNALS_H
