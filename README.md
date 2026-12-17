Arm exploration tools: https://support.arm.com/architectures/a-profile-architecture#Downloads

Latest MRA: https://developer.arm.com/-/cdn-downloads/permalink/Exploration-Tools-A64-ISA/ISA_A64/ISA_A64_xml_A_profile-2026-12.tar.gz

# Setup

```
git submodule update --init --recursive
./setup.sh
```

# Build LLVM/MLIR

```
cmake -G Ninja -S circt/llvm/llvm -B build/llvm \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_C_COMPILER=clang \
    -DCMAKE_CXX_COMPILER=clang++ \
    -DCMAKE_C_COMPILER_LAUNCHER=ccache \
    -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
    -DLLVM_ENABLE_LLD=ON \
    -DLLVM_ENABLE_ASSERTIONS=ON \
    -DLLVM_ENABLE_PROJECTS=mlir \
    -DLLVM_TARGETS_TO_BUILD=host \
    -DLLVM_INCLUDE_TESTS=OFF \
    -DLLVM_INCLUDE_BENCHMARKS=OFF \
    -DLLVM_INCLUDE_EXAMPLES=OFF \
    -DMLIR_INCLUDE_TESTS=OFF
cmake --build build/llvm
```

# Build CIRCT

```
cmake -G Ninja -S circt -B build/circt \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_C_COMPILER=clang \
    -DCMAKE_CXX_COMPILER=clang++ \
    -DCMAKE_C_COMPILER_LAUNCHER=ccache \
    -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
    -DLLVM_ENABLE_LLD=ON \
    -DLLVM_ENABLE_ASSERTIONS=ON \
    -DMLIR_DIR=$PWD/build/llvm/lib/cmake/mlir \
    -DLLVM_DIR=$PWD/build/llvm/lib/cmake/llvm
cmake --build build/circt
```

# Build isakit

```
cmake -G Ninja -S . -B build/isakit \
    -DCMAKE_BUILD_TYPE=RelWithDebInfo \
    -DCMAKE_C_COMPILER=clang \
    -DCMAKE_CXX_COMPILER=clang++ \
    -DCMAKE_C_COMPILER_LAUNCHER=ccache \
    -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
    -DLLVM_ENABLE_LLD=ON \
    -DMLIR_DIR=$PWD/build/llvm/lib/cmake/mlir \
    -DCIRCT_DIR=$PWD/build/circt/lib/cmake/circt
cmake --build build/isakit
cmake --build build/isakit --target check-isakit
```
