add_llvm_library(ASLIRGen
  IRGen.cpp
  Types.cpp
  ConstEval.cpp
  Expressions.cpp
  Statements.cpp
  Declarations.cpp

  ADDITIONAL_HEADER_DIRS
  ${ASLKIT_MAIN_INCLUDE_DIR}/aslkit/IRGen

  DEPENDS
  MLIRASLIncGen

  LINK_LIBS
  ASLASL
  ASLFrontend
  MLIRIR
  MLIRArithDialect
  MLIRControlFlowDialect
  MLIRFuncDialect
  MLIRSCFDialect
  MLIRFunctionInterfaces
  LLVMSupport
)
