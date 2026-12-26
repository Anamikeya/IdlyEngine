# Writes a C++ file that holds a text file's bytes, as `extern const std::string_view <NAME>` in the namespace NAMESPACE.
#   cmake -DINPUT=<text file> -DOUTPUT=<C++ file> -DNAMESPACE=<a::b> -DNAME=<name> -P embed_text.cmake
# As numbers, not as a string literal: MSVC ends those at 16 KB.
file(READ "${INPUT}" bytes HEX)
string(REGEX REPLACE "(................................)" "\\1\n" bytes "${bytes}")
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${bytes}")
get_filename_component(source "${INPUT}" NAME)
file(WRITE "${OUTPUT}" "// Made from ${source} by cmake/scripts/embed_text.cmake.
#include <string_view>
namespace ${NAMESPACE} {
namespace {
constexpr unsigned char bytes[] = {
${bytes}
};
}
extern const std::string_view ${NAME};
const std::string_view ${NAME}(reinterpret_cast<const char*>(bytes), sizeof bytes);
}
")
