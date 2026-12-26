// Writes every .scene of the repository as the writer of the build it is linked with writes it (Milestone 12, slice 0):
// the "old writer's output" that slice 1d's faster writer, and every slice, must reproduce byte for byte.
//   write_scenes.exe <repository root> <output folder> <scene path from the root>...
// Each output is <output folder>/<path with '/' as "__">.txt: not .scene, so nothing takes it for content.
// Built outside the build folder through tools\msvc.cmd, linked with that build's libraries:
//   cl /nologo /O2 /MD /EHsc /std:c++20 /utf-8 /Zc:__cplusplus /DNOMINMAX -Dflecs_STATIC /I Engine\Scene\include /I Engine\Core\include
//      /I Engine\ECS\include /I Engine\Commands\include /I <resources>\flecs\distr write_scenes.cpp
//      /link <build>\lib\engine_core.lib <build>\lib\engine_flecs.lib ws2_32.lib dbghelp.lib
#include <engine/scene/Scene.hpp>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <sstream>
#include <string>
int main(int argc, char **argv) {
    const std::filesystem::path root = argv[1], out = argv[2];
    for (int i = 3; i < argc; ++i) {
        std::ifstream in(root / argv[i], std::ios::binary);
        auto scene = engine::read_scene(in);
        if (!scene) { std::cerr << argv[i] << ": " << scene.error().message << '\n'; return 1; }
        std::ostringstream text;
        if (const auto written = engine::write_scene(text, scene.value()); !written) { std::cerr << argv[i] << ": " << written.error().message << '\n'; return 1; }
        std::string name;
        for (const char c : std::string(argv[i])) name += c == '/' ? std::string("__") : std::string(1, c);
        std::ofstream file(out / (name + ".txt"), std::ios::binary);
        file << text.str();
        if (!file.flush()) { std::cerr << name << ": not written\n"; return 1; }
        std::cout << argv[i] << ": " << std::filesystem::file_size(root / argv[i]) << " bytes read, " << text.str().size() << " written\n";
    }
}
