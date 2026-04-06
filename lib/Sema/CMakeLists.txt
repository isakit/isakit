add_library(ASLSema
  Env.cpp
  Polynomial.cpp
  Sema.cpp
  TypeAlgebra.cpp
)

target_link_libraries(ASLSema PUBLIC ASLAST ASLParser)
