# cmake -DID= -DIN= -DOUT= -P embed_font.cmake  (a TTF as `inline constexpr unsigned char <ID>_ttf[]`)
file(READ ${IN} hex HEX)
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${hex}")
get_filename_component(name ${IN} NAME)
file(WRITE ${OUT} "#pragma once\n// Generated from assets/fonts/${name} (SIL Open Font License 1.1). Do not edit.\n"
  "inline constexpr unsigned char ${ID}_ttf[] = {${bytes}};\n")
