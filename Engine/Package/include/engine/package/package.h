#pragma once
// Package Project (Milestone 7, D5): a folder a game runs from on its own, on 64-bit Windows 10 or later with OpenGL 4.1,
// with nothing to install:
//
//   <Game>.exe                the player, renamed
//   <Game>.pak                the game's content, cooked (cook.h)
//   materials\*.filamat       the renderer's nine Filament materials
//   VCRUNTIME140.dll ...      Visual Studio's C++ runtime: those of its DLLs the player imports
//   THIRD_PARTY_NOTICES.txt   the licences of the libraries in the player, then the project's credits file
//   PACKAGE_MANIFEST.txt      what Package Project wrote there: each file's size and SHA-256
//
// It packages into an empty folder, or one it packaged into before, and replaces or removes only what that package's
// manifest lists: anything else in the folder is left alone, and anything else where a file of the package would go stops
// it. Everything is written into a staging folder inside the package folder first and moved into place at the end, so a
// package that fails or is cancelled leaves the folder as it was. The same project and player give the same folder, byte
// for byte.
#include <engine/package/cook.h>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace engine::package {

inline constexpr std::string_view manifest_file_name = "PACKAGE_MANIFEST.txt";
inline constexpr std::string_view notices_file_name = "THIRD_PARTY_NOTICES.txt";
inline constexpr std::string_view staging_folder_name = ".package-staging";
inline constexpr std::string_view package_materials_folder = "materials";
inline constexpr std::string_view package_cancelled = assets::pack_cancelled;

// What a package is made from besides the game: the player and what goes beside it. The build puts them beside the editor
// (Engine/Player/CMakeLists.txt): engine_player.exe, materials\, msvc-runtime\ (Visual Studio's C++ runtime DLLs) and
// THIRD_PARTY_NOTICES.txt (the licences of the libraries in the player).
struct PlayerKit {
    std::filesystem::path player, materials, runtime, notices;
};
PlayerKit player_kit(const std::filesystem::path &folder);
// The folder of the running program: the editor's, or a test's, which the build puts beside the player.
std::filesystem::path program_folder();

// The DLLs a 64-bit Windows program imports, as its import table and then its delay-load table name them.
Result<std::vector<std::string>> dll_imports(const std::filesystem::path &program);
// A DLL every 64-bit Windows 10 has, so a package need not carry it: the system DLLs a game may use, by name, and the
// Universal CRT's api-ms-win-* sets. Visual Studio's C++ runtime is never one, though a machine may have it installed.
bool windows_dll(std::string_view name);
// One of Visual Studio's debug runtime DLLs, which a Debug build imports and which may not be shipped.
bool debug_runtime_dll(std::string_view name);

// A file of the package, by its path in the package folder ('/'-separated), from bytes or from a file.
struct PackageFile {
    std::string path;
    std::variant<std::filesystem::path, std::vector<std::uint8_t>> content;
};

struct PackagePlan {
    std::filesystem::path project;
    runtime::ProjectSettings settings;
    CookPlan cook;                         // What <Game>.pak holds.
    std::vector<PackageFile> files;        // Everything else but the manifest, by path.
    std::vector<std::string> runtime_dlls; // Visual Studio's DLLs the player imports, which go beside it.
    std::vector<std::string> problems;     // The cook's, the settings', the kit's and the credits': nothing is written while there are any.
    std::uint64_t bytes = 0;               // Of every file, the pack's contents included.
    [[nodiscard]] std::string program_name() const { return settings.name + ".exe"; }
    [[nodiscard]] std::string pack_name() const { return settings.name + ".pak"; }
    // Every path the package writes besides the manifest, ascending.
    [[nodiscard]] std::vector<std::string> paths() const;
    [[nodiscard]] bool ok() const { return problems.empty(); }
};
// What packaging `project` with `settings` would write, from `kit`. Reads the project and the kit; writes nothing.
PackagePlan plan_package(const std::filesystem::path &project, const runtime::ProjectSettings &settings, const PlayerKit &kit, const CookOptions &options = {});
// "the game cannot be packaged: ..." with the first few problems.
std::string problems_text(const std::vector<std::string> &problems);

// A file Package Project wrote, as its manifest lists it.
struct ManifestEntry {
    std::string path;
    std::uint64_t size = 0;
    assets::Sha256 hash{};
    bool operator==(const ManifestEntry &) const = default;
};
//   ENGINE_PACKAGE 1
//   game "Physics Shooter"
//   version "1.0"
//   complete 1
//   file "Physics Shooter.exe" 7059456 <SHA-256 in hex>     (one a file, ascending by path)
// `complete 0` is written before files move into place, listing the earlier package's files too, so whatever happens then,
// the next package knows them as its own.
struct PackageManifest {
    std::string game, version;
    bool complete = true;
    std::vector<ManifestEntry> files;
    bool operator==(const PackageManifest &) const = default;
};
std::string write_manifest(const PackageManifest &);
Result<PackageManifest> parse_manifest(std::string_view text);

// What a folder holds, for packaging into it.
struct PackageFolder {
    enum class Kind { Missing, Empty, Earlier, Refused };
    Kind kind = Kind::Missing;
    std::optional<PackageManifest> manifest; // An earlier package's.
    std::string problem;                     // Refused: why, naming what is in the way.
    [[nodiscard]] bool usable() const { return kind != Kind::Refused; }
};
// Whether a package can go into `folder`, without writing anything. With `project`, a folder inside its asset folder is
// refused; with `writes`, the paths the package would write, so is one with anything but the earlier package's there.
PackageFolder inspect_package_folder(const std::filesystem::path &folder, const std::filesystem::path &project = {},
                                     const std::vector<std::string> &writes = {});

// How far a package has got, for a progress bar, and a way to stop it. The packaging thread writes `done` and `total`.
struct PackageProgress {
    std::atomic<std::uint64_t> done{0}, total{0};
    std::atomic<bool> cancel{false};
};
struct PackageReport {
    std::filesystem::path folder;
    PackageManifest manifest;
    bool over_earlier = false;          // An earlier package was there, and this one replaced it.
    std::vector<std::string> removed;   // Files of the earlier package that this one has not.
    std::vector<std::string> unused;    // From the cook: the project's assets the game does not use, left out.
    std::vector<std::string> fixed;     // From the cook: references written to point past a redirector.
    std::uint64_t bytes = 0;            // Of the package's files, the manifest included.
    TextureReport textures;             // What the pack holds compressed.
};
// Writes the package. Fails and leaves the folder as it was when the plan has problems, the folder is refused, a file to
// replace or remove is in use (the game running from the folder) or `progress->cancel` is set (the message is then
// package_cancelled) before files move into place. Should moving them fail, the folder's manifest lists every file of the
// earlier package and this one, so packaging again finishes it.
Result<PackageReport> write_package(const PackagePlan &plan, const std::filesystem::path &folder, PackageProgress *progress = nullptr);

} // namespace engine::package
