# cmake -DID= -DSPV= -DMSL= [-DWGSL=] -DOUT= -P embed.cmake
file(READ ${SPV} hex HEX)
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${hex}")
file(READ ${MSL} msl)
set(wgsl "")
if(WGSL)
  file(READ ${WGSL} wgsl)
endif()
file(WRITE ${OUT} "#pragma once\n// Generated from ${ID}. Do not edit.\n#include <cstddef>\n"
  "inline constexpr unsigned char ${ID}_spv[] = {${bytes}};\n"
  "inline constexpr char ${ID}_msl[] = R\"FNERO_MSL(${msl})FNERO_MSL\";\n"
  "inline constexpr char ${ID}_wgsl[] = R\"FNERO_WGSL(${wgsl})FNERO_WGSL\";\n")
