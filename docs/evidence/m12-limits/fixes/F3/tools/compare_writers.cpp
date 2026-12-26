// Reads each scene with the new reader and writes it with the old and the new writer; prints whether they match.
// Built outside the build folder, through tools\msvc.cmd, from this file and the old writer:
//   git show a0ea8ba:Engine/Scene/src/Serialization.cpp > old_serialization.cpp
//   cl /TP -Dflecs_STATIC <engine_core's include folders> /EHsc /O2 -std:c++20 -MD /utf-8 /Zc:__cplusplus
//      /Dwrite_scene=old_write_scene /Dread_scene=old_read_scene -c old_serialization.cpp /Foold.obj
//   cl -Dflecs_STATIC <same includes> /EHsc /O2 -std:c++20 -MD /utf-8 compare_writers.cpp old.obj /link
//      <build>\lib\engine_core.lib <build>\lib\engine_flecs.lib ws2_32.lib dbghelp.lib
//   compare_writers.exe <scene>...
#include <engine/scene/Scene.hpp>
#include <fstream>
#include <iostream>
#include <sstream>
namespace engine {
Result<void> old_write_scene(std::ostream &, const SceneSnapshot &);
Result<SceneSnapshot> old_read_scene(std::istream &);
}
int main(int argc, char **argv) {
    int bad = 0;
    for (int i = 1; i < argc; ++i) {
        std::ifstream in(argv[i], std::ios::binary);
        std::stringstream text; text << in.rdbuf();
        std::istringstream a(text.str()), b(text.str());
        auto n = engine::read_scene(a);
        auto o = engine::old_read_scene(b);
        if (!n || !o) { std::cout << argv[i] << ": read new=" << (n ? "ok" : n.error().message) << " old=" << (o ? "ok" : o.error().message) << '\n'; ++bad; continue; }
        std::ostringstream wn, wo;
        auto rn = engine::write_scene(wn, n.value());
        auto ro = engine::old_write_scene(wo, o.value());
        const bool same = rn && ro && wn.str() == wo.str();
        std::cout << argv[i] << ": " << wn.str().size() << " bytes, " << (same ? "identical" : "DIFFERENT") << '\n';
        if (!same) ++bad;
    }
    return bad;
}
