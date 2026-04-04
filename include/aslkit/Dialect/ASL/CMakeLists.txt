set(LLVM_TARGET_DEFINITIONS ASL.td)

mlir_tablegen(ASL.h.inc -gen-op-decls)
mlir_tablegen(ASL.cpp.inc -gen-op-defs)
mlir_tablegen(ASLTypes.h.inc -gen-typedef-decls -typedefs-dialect=asl)
mlir_tablegen(ASLTypes.cpp.inc -gen-typedef-defs -typedefs-dialect=asl)
mlir_tablegen(ASLDialect.h.inc -gen-dialect-decls -dialect=asl)
mlir_tablegen(ASLDialect.cpp.inc -gen-dialect-defs -dialect=asl)
add_public_tablegen_target(MLIRASLIncGen)
