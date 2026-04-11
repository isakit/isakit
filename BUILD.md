# Build LLVM/MLIR

```
cmake -G Ninja -S circt/llvm/llvm -B circt/llvm/build \
    -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
    -DCMAKE_C_COMPILER_LAUNCHER=ccache \
    -DCMAKE_C_COMPILER=clang \
    -DCMAKE_CXX_COMPILER=clang++ \
    -DLLVM_ENABLE_LLD=ON \
    -DLLVM_ENABLE_ASSERTIONS=ON \
    -DLLVM_ENABLE_PROJECTS=mlir \
    -DLLVM_TARGETS_TO_BUILD="" \
    -DLLVM_BUILD_TOOLS=OFF \
    -DLLVM_INCLUDE_TESTS=OFF \
    -DLLVM_INCLUDE_BENCHMARKS=OFF \
    -DLLVM_INCLUDE_EXAMPLES=OFF \
    -DMLIR_INCLUDE_TESTS=OFF \
    -DMLIR_INCLUDE_INTEGRATION_TESTS=OFF \
    -DMLIR_BUILD_MLIR_C_DYLIB=OFF \
    -DCMAKE_BUILD_TYPE=Release
cmake --build circt/llvm/build
```

# Build CIRCT

```
cmake -G Ninja -S circt -B circt/build \
    -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
    -DCMAKE_C_COMPILER_LAUNCHER=ccache \
    -DCMAKE_C_COMPILER=clang \
    -DCMAKE_CXX_COMPILER=clang++ \
    -DLLVM_ENABLE_LLD=ON \
    -DMLIR_DIR=$PWD/circt/llvm/build/lib/cmake/mlir \
    -DLLVM_DIR=$PWD/circt/llvm/build/lib/cmake/llvm \
    -DCMAKE_BUILD_TYPE=Release
cmake --build circt/build
```

# Build SLKit

```
cmake -G Ninja -S . -B build \
    -DMLIR_DIR=$PWD/circt/llvm/build/lib/cmake/mlir \
    -DCIRCT_DIR=$PWD/circt/build/lib/cmake/circt \
    -DCMAKE_C_COMPILER=clang \
    -DCMAKE_CXX_COMPILER=clang++ \
    -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build
```
