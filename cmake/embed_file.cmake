# Usage: cmake -DINPUT=<file> -DOUTPUT=<file.cpp> -DSYMBOL=<name> -P embed_file.cmake
# Writes a C++ source defining `extern const std::string_view mw::detail::<SYMBOL>`.
file(READ "${INPUT}" hex HEX)
string(LENGTH "${hex}" len)
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "'\\\\x\\1'," bytes "${hex}")
file(WRITE "${OUTPUT}"
"// Generated from ${INPUT} by cmake/embed_file.cmake. Do not edit.\n"
"#include <string_view>\n"
"namespace mw::detail {\n"
"static const char ${SYMBOL}_data[] = {${bytes}};\n"
"extern const std::string_view ${SYMBOL}{${SYMBOL}_data, sizeof(${SYMBOL}_data)};\n"
"}\n")
