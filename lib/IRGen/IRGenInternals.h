//===- IRGenInternals.h - ASL IRGen internal state --------------*- C++ -*-===//
//
// Internal state and helpers for the ASL-to-MLIR conversion.
//
//===----------------------------------------------------------------------===//

#ifndef ASLKIT_IRGEN_IRGENINTERNALS_H
#define ASLKIT_IRGEN_IRGENINTERNALS_H

#include "aslkit/IRGen/IRGen.h"
#include "aslkit/Dialect/ASL/ASLDialect.h"
#include "aslkit/Dialect/ASL/ASLOps.h"
#include "aslkit/Dialect/ASL/ASLTypes.h"
#include "aslkit/Frontend/AST.h"
#include "mlir/IR/Builders.h"
#include "mlir/IR/BuiltinOps.h"
#include "mlir/IR/MLIRContext.h"
#include "llvm/ADT/ScopedHashTable.h"
#include "llvm/ADT/StringMap.h"

namespace aslkit {

/// Central state for the ASL-to-MLIR conversion. Holds the MLIR builder,
/// symbol tables, and type environment.
///
/// This follows the pattern used by CIRCT's ImportVerilog: a single Context
/// struct owns all conversion state and is passed to conversion functions.
struct Context {
  /// The MLIR context.
  mlir::MLIRContext *mlirCtx;

  /// The target module to populate.
  mlir::ModuleOp module;

  /// Options controlling IRGen behavior.
  IRGenOptions options;

  /// The MLIR op builder, positioned at the current insertion point.
  mlir::OpBuilder builder;

  /// Location to use when no source location is available.
  mlir::Location unknownLoc;

  // -----------------------------------------------------------------------
  // Symbol tables
  // -----------------------------------------------------------------------

  /// Maps local variable names to their current SSA values. Scoped: pushing
  /// a new scope (e.g. entering a function body or block) and popping it on
  /// exit automatically restores the previous bindings.
  using ValueScope = llvm::ScopedHashTableScope<llvm::StringRef, mlir::Value>;
  llvm::ScopedHashTable<llvm::StringRef, mlir::Value> valueSymbols;

  /// Maps global type names to their MLIR types. Populated lazily by
  /// convertType when it encounters a TNamed reference.
  llvm::StringMap<mlir::Type> typeTable;

  /// Maps type names to their AST declarations. Built by registerTypes,
  /// used by convertType to resolve TNamed on demand.
  llvm::StringMap<const ast::TypeDecl *> typeDeclTable;

  /// Maps enum type names to their ordered label lists. Needed for
  /// enum -> integer conversion and enum_array sizing.
  llvm::StringMap<llvm::SmallVector<std::string>> enumLabels;

  /// Maps global variable names to their MLIR types.
  llvm::StringMap<mlir::Type> globalTypes;

  /// Maps constant globals (declared with 'let') to their initial value
  /// expression. read_global is replaced by evaluating this expression.
  llvm::StringMap<const ast::Expr *> constGlobals;

  /// Maps generic function names to their AST declarations. Built during
  /// registerTypes, used for monomorphization.
  llvm::StringMap<const ast::Func *> funcTable;

  /// Parameter bindings for monomorphization. Maps parameter names (e.g. "N")
  /// to concrete integer values (e.g. 32).
  using ParamBindings = llvm::StringMap<llvm::APInt>;

  /// Current function's parameter bindings. Set by convertFunc, used by
  /// convertExpr to resolve parameter references like E_Var("N").
  ParamBindings currentParams;

  /// Runtime parameter values for dynamic-width functions. Maps parameter
  /// names to SSA values when a function is compiled with runtime type
  /// parameters. Set by convertFunc for dynamic instances.
  llvm::StringMap<mlir::Value> dynParamValues;

  /// Counter for generating unique anonymous type names.
  unsigned anonTypeCounter = 0;

  // -----------------------------------------------------------------------
  // Construction
  // -----------------------------------------------------------------------

  Context(mlir::ModuleOp module)
      : mlirCtx(module.getContext()), module(module), builder(module),
        unknownLoc(mlir::UnknownLoc::get(module.getContext())) {}

  /// Convert an AST source position to an MLIR FileLineColLoc.
  mlir::Location loc(const ast::Position &pos) {
    if (pos.filename.empty())
      return unknownLoc;
    return mlir::FileLineColLoc::get(
        mlir::StringAttr::get(mlirCtx, pos.filename), pos.line, pos.col);
  }

  // -----------------------------------------------------------------------
  // Type conversion
  // -----------------------------------------------------------------------

  /// Try to evaluate an AST expression as a non-negative constant unsigned.
  /// Handles integer literals and parameterized variables via params.
  std::optional<unsigned> evalConstUInt(const ast::Expr &expr,
                                        const ParamBindings &params = {});

  /// Convert an ASL AST type to an MLIR type.
  mlir::Type convertType(const ast::Ty &ty, const ParamBindings &params = {});

  /// Convert an AST field list to MLIR FieldInfo array.
  std::optional<llvm::SmallVector<asl::FieldInfo>>
  convertFields(const std::vector<ast::Field> &fields,
                const ParamBindings &params = {});

  // -----------------------------------------------------------------------
  // Expression conversion
  // -----------------------------------------------------------------------

  /// Convert an ASL expression to an MLIR Value (rvalue).
  /// For tuple-producing expressions, returns the first element only.
  mlir::Value convertExpr(const ast::Expr &expr);

  /// Convert an ASL expression, returning multiple values for tuples.
  llvm::SmallVector<mlir::Value> convertExprMulti(const ast::Expr &expr);

  /// Return the MLIR type of an AST expression without emitting any ops.
  mlir::Type convertExprType(const ast::Expr &expr);

  /// Convert an ASL call expression. Handles monomorphization for
  /// parameterized calls.
  mlir::Value convertCall(const ast::Call &call, mlir::Location loc);

  /// Try to lower a stdlib call to an IR op. Returns nullptr if the call is
  /// not a recognized stdlib builtin.
  mlir::Value tryConvertStdlibCall(const ast::Call &call, mlir::Location loc);

  /// Try to lower a stdlib call with dynamic (non-constant) type parameters
  /// to .dyn IR ops. Returns {} if not a recognized builtin.
  mlir::Value tryConvertStdlibCallDyn(const ast::Call &call,
                                      mlir::Location loc);

  /// Emit an !asl.int constant.
  mlir::Value makeIntConst(int64_t val);

  /// Emit a single slice extraction, using static ops when bounds are
  /// constant and .dyn ops when they are not.
  mlir::Value emitSlice(const ast::Slice &s, mlir::Value input,
                        mlir::Location loc);

  /// Coerce a bitvector value to a target type, inserting BitsToDynOp or
  /// BitsFromDynOp as needed. Returns the value unchanged if no coercion
  /// is needed.
  mlir::Value coerceBits(mlir::Value val, mlir::Type targetTy,
                         mlir::Location loc);

  /// Convert an ASL literal to an MLIR Value.
  mlir::Value convertLiteral(const ast::Literal &lit, mlir::Location loc);

  /// Convert an ASL binary operation to an MLIR Value.
  mlir::Value convertBinop(ast::BinOp op, mlir::Value lhs, mlir::Value rhs,
                           mlir::Location loc);
  mlir::Value convertUnop(ast::UnOp op, mlir::Value operand,
                          mlir::Location loc);

  /// Emit a short-circuit boolean: one branch evaluates rhsExpr, the other
  /// yields constVal. If thenIsConst is true, then branch gets the constant
  /// and else branch gets rhsExpr; otherwise reversed.
  mlir::Value convertShortCircuit(mlir::Value cond, const ast::Expr &rhsExpr,
                                  bool thenIsConst, bool constVal,
                                  mlir::Location loc);

  /// Convert an EPattern expression to a boolean (i1) value.
  mlir::Value convertPattern(const ast::Expr &scrutinee,
                             const ast::Pattern &pattern);

  // -----------------------------------------------------------------------
  // Statement conversion
  // -----------------------------------------------------------------------

  /// Convert an ASL statement, emitting MLIR ops at the current insertion
  /// point.
  mlir::LogicalResult convertStmt(const ast::Stmt &stmt);

  // -----------------------------------------------------------------------
  // L-expression conversion
  // -----------------------------------------------------------------------

  /// Convert an l-expression assignment: given the LHS and the RHS value,
  /// emit the appropriate read-modify-write chain and update the symbol
  /// table.
  mlir::LogicalResult convertAssign(const ast::LExpr &lexpr, mlir::Value rhs);

  /// Read the current value of an l-expression (for read-modify-write).
  mlir::Value convertLExprToValue(const ast::LExpr &lexpr);

  // -----------------------------------------------------------------------
  // Declaration conversion
  // -----------------------------------------------------------------------

  /// First pass: register all type declarations and enum labels in the
  /// type table.
  mlir::LogicalResult registerTypes(const ast::AST &ast);

  /// Second pass: convert all declarations (functions, globals, type decls)
  /// to MLIR ops.
  mlir::LogicalResult convertDecls(const ast::AST &ast);

  /// Convert a single top-level declaration.
  mlir::LogicalResult convertDecl(const ast::Decl &decl);

  /// Convert a function declaration to an asl.func op. For monomorphized
  /// instances, pass the mangled name and concrete parameter bindings.
  /// For dynamic instances (runtime type parameters), pass empty params
  /// and the parameter names in dynParams; these become extra !asl.int
  /// arguments prepended to the function signature.
  mlir::LogicalResult convertFunc(const ast::Func &func, mlir::Location loc,
                                  llvm::StringRef nameOverride = {},
                                  const ParamBindings &params = {},
                                  llvm::ArrayRef<std::string> dynParams = {});

  /// Convert a type declaration.
  mlir::LogicalResult convertTypeDecl(const ast::TypeDecl &td,
                                      mlir::Location loc);
};

} // namespace aslkit

#endif // ASLKIT_IRGEN_IRGENINTERNALS_H
