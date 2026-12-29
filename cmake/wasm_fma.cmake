# cmake -DIN= -DOUT= -P wasm_fma.cmake
# WebAssembly has no fused multiply-add, so the wasm backend splits llvm.fmuladd into a multiply and
# an add: rounded twice, unlike arm64 and x86-64 (-mfma). llvm.fma always fuses (here a libm call,
# exactly rounded), which keeps js_math.cpp bit for bit with the native builds. See CMakeLists.txt.
file(READ ${IN} ir)
string(REPLACE "llvm.fmuladd." "llvm.fma." out "${ir}")
if(out STREQUAL ir)
  message(FATAL_ERROR "cmake/wasm_fma.cmake: no llvm.fmuladd found in ${IN}")
endif()
file(WRITE ${OUT} "${out}")
