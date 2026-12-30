#include <engine/package/package.h>
#include <engine/assets/importers.h>
#include <engine/renderer/DesktopRenderer.hpp>
#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace engine::package {
namespace {
namespace fs = std::filesystem;

constexpr std::uint64_t max_notices_bytes = 4ull << 20, max_credits_bytes = 1ull << 20, max_manifest_bytes = 4ull << 20;
constexpr std::uint64_t max_program_bytes = 512ull << 20;
constexpr std::size_t chunk_bytes = 1 << 20;

std::string utf8(const fs::path &path) {
    const auto text = path.u8string();
    return {reinterpret_cast<const char *>(text.data()), text.size()};
}
fs::path from_utf8(std::string_view text) { return fs::path(std::u8string(reinterpret_cast<const char8_t *>(text.data()), text.size())); }
// Windows compares file names without case, so the package does too: an earlier package's "Game.exe" is the new "game.exe".
std::string lower(std::string_view text) {
    std::string out(text);
    for (auto &c : out) c = char(std::tolower(static_cast<unsigned char>(c)));
    return out;
}
bool cancelled(const PackageProgress *progress) { return progress && progress->cancel.load(); }
// Text with LF endings: CMake writes the kit's notices with CRLF on Windows, and a credits file may have either.
std::string with_lf(std::string text) {
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i)
        if (!(text[i] == '\r' && i + 1 < text.size() && text[i + 1] == '\n')) out += text[i];
    return out;
}
Error cancel_error() { return fail(ErrorCode::InvalidState, std::string(package_cancelled)); }

Result<std::string> read_text(const fs::path &file, std::uint64_t limit, const std::string &what) {
    std::error_code ec;
    if (!fs::is_regular_file(file, ec)) return fail(ErrorCode::NotFound, what + " (" + utf8(file) + ") is not there");
    const auto size = fs::file_size(file, ec);
    if (ec) return fail(ErrorCode::InvalidState, what + " (" + utf8(file) + ") cannot be read");
    if (size > limit) return fail(ErrorCode::InvalidArgument, what + " (" + utf8(file) + ") is larger than " + std::to_string(limit >> 20) + " MB");
    std::ifstream in(file, std::ios::binary);
    std::string text(static_cast<std::size_t>(size), '\0');
    in.read(text.data(), static_cast<std::streamsize>(size));
    if (!in) return fail(ErrorCode::InvalidState, what + " (" + utf8(file) + ") cannot be read");
    return text;
}
std::uint64_t size_of(const PackageFile &file) {
    if (const auto *bytes = std::get_if<std::vector<std::uint8_t>>(&file.content)) return bytes->size();
    std::error_code ec;
    const auto size = fs::file_size(std::get<fs::path>(file.content), ec);
    return ec ? 0 : size;
}

// ---- The manifest ----
std::optional<std::string> quoted(std::string_view text) {
    if (text.size() < 2 || text.front() != '"' || text.back() != '"') return std::nullopt;
    const auto inside = text.substr(1, text.size() - 2);
    if (std::ranges::any_of(inside, [](char c) { return c == '"' || c == '\\' || static_cast<unsigned char>(c) < 32 || c == 127; })) return std::nullopt;
    return std::string(inside);
}
std::optional<assets::Sha256> from_hex(std::string_view text) {
    if (text.size() != 64) return std::nullopt;
    assets::Sha256 out{};
    for (std::size_t i = 0; i < 32; ++i) {
        const auto digit = [](char c) -> int { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
        const int high = digit(text[2 * i]), low = digit(text[2 * i + 1]);
        if (high < 0 || low < 0) return std::nullopt;
        out[i] = static_cast<std::uint8_t>(high * 16 + low);
    }
    return out;
}
// A path a package may write: relative, '/'-separated, inside the folder, and neither the manifest nor the staging folder.
bool package_path(std::string_view path) {
    const auto normalized = assets::normalize_asset_path(path);
    if (!normalized || normalized.value() != path) return false;
    const auto key = lower(path);
    const auto staging = lower(staging_folder_name);
    return key != lower(manifest_file_name) && key != staging && !key.starts_with(staging + "/");
}

// ---- Writing files ----
// Copies one file of the package to `to`, hashing it on the way.
Result<ManifestEntry> write_file(const PackageFile &file, const fs::path &to, PackageProgress *progress) {
    std::error_code ec;
    fs::create_directories(to.parent_path(), ec);
    std::ofstream out(to, std::ios::binary | std::ios::trunc);
    if (!out) return fail(ErrorCode::InvalidState, "cannot write " + utf8(to));
    ManifestEntry entry{file.path, 0, {}};
    assets::Sha256Stream hash;
    if (const auto *bytes = std::get_if<std::vector<std::uint8_t>>(&file.content)) {
        out.write(reinterpret_cast<const char *>(bytes->data()), static_cast<std::streamsize>(bytes->size()));
        hash.add(*bytes);
        entry.size = bytes->size();
        if (progress) progress->done += entry.size;
    } else {
        const auto &source = std::get<fs::path>(file.content);
        std::ifstream in(source, std::ios::binary);
        if (!in) return fail(ErrorCode::NotFound, "cannot read " + utf8(source) + " for " + file.path);
        std::vector<char> chunk(chunk_bytes);
        while (in) {
            if (cancelled(progress)) return cancel_error();
            in.read(chunk.data(), static_cast<std::streamsize>(chunk.size()));
            const auto got = static_cast<std::size_t>(in.gcount());
            if (got == 0) break;
            out.write(chunk.data(), static_cast<std::streamsize>(got));
            hash.add(reinterpret_cast<const std::uint8_t *>(chunk.data()), got);
            entry.size += got;
            if (progress) progress->done += got;
        }
        if (in.bad()) return fail(ErrorCode::InvalidState, "cannot read " + utf8(source) + " for " + file.path);
    }
    out.close();
    if (!out) return fail(ErrorCode::InvalidState, "cannot write " + utf8(to));
    entry.hash = hash.finish();
    return entry;
}
Result<ManifestEntry> hash_file(const fs::path &file, const std::string &path) {
    std::ifstream in(file, std::ios::binary);
    if (!in) return fail(ErrorCode::InvalidState, "cannot read " + utf8(file));
    ManifestEntry entry{path, 0, {}};
    assets::Sha256Stream hash;
    std::vector<char> chunk(chunk_bytes);
    while (in) {
        in.read(chunk.data(), static_cast<std::streamsize>(chunk.size()));
        const auto got = static_cast<std::size_t>(in.gcount());
        if (got == 0) break;
        hash.add(reinterpret_cast<const std::uint8_t *>(chunk.data()), got);
        entry.size += got;
    }
    if (in.bad()) return fail(ErrorCode::InvalidState, "cannot read " + utf8(file));
    entry.hash = hash.finish();
    return entry;
}
Result<void> write_text(const fs::path &file, const std::string &text) {
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out << text;
    out.close();
    if (!out) return fail(ErrorCode::InvalidState, "cannot write " + utf8(file));
    return {};
}
// A file that cannot be opened for writing cannot be replaced: on Windows, a program that is running, a DLL it has loaded
// or a file that is read-only. Opening it this way changes nothing in it.
bool replaceable(const fs::path &file) {
    std::fstream f(file, std::ios::in | std::ios::out | std::ios::binary);
    return f.is_open();
}
bool inside(const fs::path &path, const fs::path &folder) {
    const auto relative = path.lexically_relative(folder);
    return !relative.empty() && *relative.begin() != "..";
}
} // namespace

PlayerKit player_kit(const std::filesystem::path &folder) {
    return {folder / "engine_player.exe", folder / "materials", folder / "msvc-runtime", folder / std::string(notices_file_name)};
}

std::filesystem::path program_folder() {
#ifdef _WIN32
    std::wstring name(MAX_PATH, L'\0');
    for (;;) {
        const auto length = GetModuleFileNameW(nullptr, name.data(), DWORD(name.size()));
        if (length == 0) return {};
        if (length < name.size()) {
            name.resize(length);
            break;
        }
        if (name.size() >= 32768) return {};
        name.resize(name.size() * 2);
    }
    return fs::path(name).parent_path();
#else
    std::error_code ec;
    const auto self = fs::read_symlink("/proc/self/exe", ec);
    return ec ? fs::path{} : self.parent_path();
#endif
}

Result<std::vector<std::string>> dll_imports(const std::filesystem::path &program) {
    std::error_code ec;
    const auto size = fs::file_size(program, ec);
    if (ec) return fail(ErrorCode::NotFound, utf8(program) + " cannot be read");
    if (size > max_program_bytes) return fail(ErrorCode::InvalidArgument, utf8(program) + " is larger than 512 MB");
    std::vector<std::uint8_t> image(static_cast<std::size_t>(size));
    {
        std::ifstream in(program, std::ios::binary);
        in.read(reinterpret_cast<char *>(image.data()), static_cast<std::streamsize>(size));
        if (!in) return fail(ErrorCode::InvalidState, utf8(program) + " cannot be read");
    }
    const auto bad = [&](const char *why) { return fail(ErrorCode::ParseError, utf8(program) + " is not a 64-bit Windows program: " + why); };
    const auto u16 = [&](std::uint64_t at) -> std::uint32_t { return at + 2 <= image.size() ? std::uint32_t(image[at]) | std::uint32_t(image[at + 1]) << 8 : 0; };
    const auto u32 = [&](std::uint64_t at) -> std::uint32_t {
        return at + 4 <= image.size() ? std::uint32_t(image[at]) | std::uint32_t(image[at + 1]) << 8 | std::uint32_t(image[at + 2]) << 16 | std::uint32_t(image[at + 3]) << 24 : 0;
    };
    if (image.size() < 64 || image[0] != 'M' || image[1] != 'Z') return bad("it has no MZ header");
    const std::uint64_t pe = u32(0x3C);
    if (u32(pe) != 0x00004550) return bad("it has no PE header");
    const std::uint64_t coff = pe + 4, optional = coff + 20;
    const auto sections = u16(coff + 2), optional_size = u16(coff + 16);
    if (u16(coff) != 0x8664) return bad("it is not for x64");
    if (u16(optional) != 0x20B || optional_size < 112) return bad("its optional header is not PE32+");
    const auto directories = u32(optional + 108);
    const auto directory = [&](std::uint32_t index) -> std::uint32_t {
        return index < directories && 112 + 8ull * (index + 1) <= optional_size ? u32(optional + 112 + 8ull * index) : 0;
    };
    const std::uint64_t table = optional + optional_size;
    if (table + 40ull * sections > image.size()) return bad("its section table runs past the end of the file");
    // Where an address in the loaded image is in the file.
    const auto file_offset = [&](std::uint32_t rva) -> std::optional<std::uint64_t> {
        for (std::uint32_t i = 0; i < sections; ++i) {
            const auto at = table + 40ull * i;
            const std::uint64_t start = u32(at + 12), length = std::max(u32(at + 8), u32(at + 16)), raw = u32(at + 20);
            if (rva >= start && rva < start + length) {
                const auto offset = raw + (rva - start);
                return offset < image.size() ? std::optional<std::uint64_t>(offset) : std::nullopt;
            }
        }
        return std::nullopt;
    };
    const auto name_at = [&](std::uint32_t rva) -> std::optional<std::string> {
        const auto at = file_offset(rva);
        if (!at) return std::nullopt;
        std::string name;
        for (auto i = *at; i < image.size(); ++i) {
            if (image[i] == 0) return name.empty() ? std::nullopt : std::optional<std::string>(name);
            if (name.size() == 255) break;
            name += char(image[i]);
        }
        return std::nullopt;
    };
    std::vector<std::string> out;
    // The import table: 20-byte descriptors, the DLL's name at 12, ended by one of zeros. Then the delay-load table:
    // 32-byte descriptors, the name at 4.
    for (const auto [index, step, name_field] : {std::array<std::uint32_t, 3>{1, 20, 12}, std::array<std::uint32_t, 3>{13, 32, 4}}) {
        const auto rva = directory(index);
        if (!rva) continue;
        const auto first = file_offset(rva);
        if (!first) return bad("an import table is outside the file");
        for (std::uint64_t at = *first;; at += step) {
            if (at + step > image.size()) return bad("an import table runs past the end of the file");
            if (std::all_of(image.begin() + std::ptrdiff_t(at), image.begin() + std::ptrdiff_t(at + step), [](std::uint8_t b) { return b == 0; })) break;
            const auto name = name_at(u32(at + name_field));
            if (!name) return bad("an imported DLL's name is outside the file");
            out.push_back(*name);
            if (out.size() > 4096) return bad("it names more than 4096 DLLs");
        }
    }
    return out;
}

bool windows_dll(std::string_view name) {
    const auto key = lower(name);
    if (key.starts_with("api-ms-win-") || key.starts_with("ext-ms-win-")) return true;
    // Parts of every 64-bit Windows 10, which a game may need: the Universal CRT (ucrtbase.dll) is one since Windows 10.
    static constexpr std::array<std::string_view, 37> system{
        "advapi32.dll", "bcrypt.dll",   "comctl32.dll", "comdlg32.dll", "crypt32.dll",  "d3d11.dll",    "d3d12.dll",    "dbghelp.dll",
        "dinput8.dll",  "dwmapi.dll",   "dxgi.dll",     "gdi32.dll",    "hid.dll",      "imm32.dll",    "iphlpapi.dll", "kernel32.dll",
        "ntdll.dll",    "ole32.dll",    "oleaut32.dll", "opengl32.dll", "powrprof.dll", "psapi.dll",    "setupapi.dll", "shcore.dll",
        "shell32.dll",  "shlwapi.dll",  "ucrtbase.dll", "user32.dll",   "userenv.dll",  "uxtheme.dll",  "version.dll",  "winmm.dll",
        "winspool.drv", "ws2_32.dll",   "wsock32.dll",  "xinput1_4.dll", "dsound.dll"};
    return std::ranges::find(system, key) != system.end();
}

bool debug_runtime_dll(std::string_view name) {
    const auto key = lower(name);
    if (key == "ucrtbased.dll") return true;
    const bool visual_studio = key.starts_with("vcruntime") || key.starts_with("msvcp") || key.starts_with("concrt") || key.starts_with("vccorlib");
    return visual_studio && key.ends_with("d.dll");
}

std::vector<std::string> PackagePlan::paths() const {
    std::vector<std::string> out{pack_name()};
    for (const auto &file : files) out.push_back(file.path);
    std::ranges::sort(out);
    return out;
}

std::string problems_text(const std::vector<std::string> &problems) {
    std::string message = "the game cannot be packaged: ";
    for (std::size_t i = 0; i < problems.size() && i < 3; ++i) message += (i ? "; " : "") + problems[i];
    if (problems.size() > 3) message += "; and " + std::to_string(problems.size() - 3) + " more";
    return message;
}

PackagePlan plan_package(const std::filesystem::path &project, const runtime::ProjectSettings &settings, const PlayerKit &kit, const CookOptions &options) {
    PackagePlan plan;
    plan.project = project;
    plan.settings = settings;
    if (auto valid = runtime::validate_project_settings(settings); !valid) {
        plan.problems.push_back("The project settings: " + valid.error().message);
        return plan;
    }
    plan.cook = plan_cook(project, settings, options);
    for (const auto &problem : plan.cook.problems) plan.problems.push_back(problem.text());
    const auto add = [&](std::string path, std::variant<fs::path, std::vector<std::uint8_t>> content) { plan.files.push_back({std::move(path), std::move(content)}); };

    // The player, and the DLLs it imports that Windows does not have, which come from the kit's runtime folder.
    std::error_code ec;
    if (!fs::is_regular_file(kit.player, ec)) {
        plan.problems.push_back("The player is not beside the editor (" + utf8(kit.player) + "): build the engine_player target");
    } else {
        add(plan.program_name(), kit.player);
        std::map<std::string, fs::path> runtime;
        for (const auto &entry : fs::directory_iterator(kit.runtime, ec))
            if (entry.is_regular_file(ec)) runtime[lower(utf8(entry.path().filename()))] = entry.path();
        const auto imports = dll_imports(kit.player);
        if (!imports) plan.problems.push_back("The player: " + imports.error().message);
        else
            for (const auto &dll : imports.value()) {
                if (debug_runtime_dll(dll)) {
                    plan.problems.push_back("The player is a Debug build: it needs " + dll + ", one of Visual Studio's debug libraries, which may not be shipped. Package from a Release build");
                    break;
                }
                if (windows_dll(dll)) continue;
                const auto found = runtime.find(lower(dll));
                if (found == runtime.end()) {
                    plan.problems.push_back("The player needs " + dll + ", which is not part of Windows and not in " + utf8(kit.runtime));
                    continue;
                }
                const auto name = utf8(found->second.filename());
                if (std::ranges::find(plan.runtime_dlls, name) != plan.runtime_dlls.end()) continue;
                plan.runtime_dlls.push_back(name);
                add(name, found->second);
            }
    }
    for (const auto name : renderer::material_files) {
        const auto file = kit.materials / std::string(name);
        if (fs::is_regular_file(file, ec)) add(std::string(package_materials_folder) + "/" + std::string(name), file);
        else plan.problems.push_back("The player's material " + std::string(name) + " is not in " + utf8(kit.materials) + ": build the player_kit target");
    }

    // The notices: the libraries in the player, then the game's own credits.
    auto notices = read_text(kit.notices, max_notices_bytes, "The engine's notices");
    if (!notices) plan.problems.push_back(notices.error().message + ": build the player_kit target");
    std::string text = notices ? with_lf(notices.value()) : std::string{};
    if (!settings.credits.empty()) {
        const auto credits = read_text(project / from_utf8(settings.credits), max_credits_bytes, "The credits file " + settings.credits);
        if (!credits) plan.problems.push_back(credits.error().message);
        else {
            const std::string rule(80, '=');
            if (!text.empty() && text.back() != '\n') text += '\n';
            text += "\n" + rule + "\n" + settings.name + " " + settings.version + ": the game's credits, from " + settings.credits + "\n" + rule + "\n\n" + with_lf(credits.value());
            if (!text.empty() && text.back() != '\n') text += '\n';
        }
    }
    add(std::string(notices_file_name), std::vector<std::uint8_t>(text.begin(), text.end()));

    std::ranges::sort(plan.files, {}, &PackageFile::path);
    plan.bytes = plan.cook.bytes;
    for (const auto &file : plan.files) plan.bytes += size_of(file);
    // Two files of one name, as Windows sees names: the game called "THIRD_PARTY_NOTICES.txt" without its .exe, say.
    std::set<std::string> seen{lower(plan.pack_name())};
    for (const auto &file : plan.files)
        if (!seen.insert(lower(file.path)).second) plan.problems.push_back("Two files of the package would be called " + file.path);
    return plan;
}

std::string write_manifest(const PackageManifest &m) {
    std::string out = "ENGINE_PACKAGE 1\n";
    out += "game \"" + m.game + "\"\n";
    out += "version \"" + m.version + "\"\n";
    out += std::string("complete ") + (m.complete ? "1" : "0") + "\n";
    for (const auto &f : m.files) out += "file \"" + f.path + "\" " + std::to_string(f.size) + ' ' + assets::to_hex(f.hash) + '\n';
    return out;
}

Result<PackageManifest> parse_manifest(std::string_view text) {
    std::istringstream in{std::string(text)};
    std::string line;
    if (!std::getline(in, line)) return fail(ErrorCode::ParseError, "it is empty");
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line != "ENGINE_PACKAGE 1") return fail(ErrorCode::ParseError, "it does not start with ENGINE_PACKAGE 1");
    PackageManifest m;
    std::set<std::string> keys, paths;
    for (int number = 2; std::getline(in, line); ++number) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        const auto where = "line " + std::to_string(number) + ": ";
        const auto space = line.find(' ');
        const std::string key = line.substr(0, space);
        const std::string_view value = space == std::string::npos ? std::string_view{} : std::string_view(line).substr(space + 1);
        if (key != "file" && !keys.insert(key).second) return fail(ErrorCode::ParseError, where + "'" + key + "' is given twice");
        if (key == "game" || key == "version") {
            const auto v = quoted(value);
            if (!v) return fail(ErrorCode::ParseError, where + "'" + key + "' takes text in quotes");
            (key == "game" ? m.game : m.version) = *v;
        } else if (key == "complete") {
            if (value != "0" && value != "1") return fail(ErrorCode::ParseError, where + "'complete' is 0 or 1");
            m.complete = value == "1";
        } else if (key == "file") {
            const auto close = value.find('"', 1);
            if (value.empty() || value.front() != '"' || close == std::string_view::npos) return fail(ErrorCode::ParseError, where + "a file's path is in quotes");
            const auto path = quoted(value.substr(0, close + 1));
            const auto rest = value.substr(close + 1);
            const auto gap = rest.size() > 1 && rest.front() == ' ' ? rest.find(' ', 1) : std::string_view::npos;
            if (!path || gap == std::string_view::npos) return fail(ErrorCode::ParseError, where + "a file is \"path\" size hash");
            if (!package_path(*path)) return fail(ErrorCode::ParseError, where + "'" + *path + "' is not a path inside the folder");
            if (!paths.insert(lower(*path)).second) return fail(ErrorCode::ParseError, where + "'" + *path + "' is listed twice");
            ManifestEntry entry{*path, 0, {}};
            const auto size_text = rest.substr(1, gap - 1);
            const auto [end, error] = std::from_chars(size_text.data(), size_text.data() + size_text.size(), entry.size);
            const auto hash = from_hex(rest.substr(gap + 1));
            if (error != std::errc{} || end != size_text.data() + size_text.size() || !hash) return fail(ErrorCode::ParseError, where + "a file is \"path\" size hash");
            entry.hash = *hash;
            m.files.push_back(std::move(entry));
        } else {
            return fail(ErrorCode::ParseError, where + "unknown key '" + key + "'");
        }
    }
    if (!keys.contains("game") || !keys.contains("complete")) return fail(ErrorCode::ParseError, "it names no game, or does not say whether it is complete");
    return m;
}

PackageFolder inspect_package_folder(const std::filesystem::path &folder, const std::filesystem::path &project, const std::vector<std::string> &writes) {
    PackageFolder out;
    const auto refuse = [&](std::string why) {
        out.kind = PackageFolder::Kind::Refused;
        out.manifest.reset();
        out.problem = std::move(why);
        return out;
    };
    if (folder.empty()) return refuse("No folder is given");
    std::error_code ec;
    const auto where = fs::weakly_canonical(fs::absolute(folder, ec), ec);
    if (ec) return refuse(utf8(folder) + " is not a folder that can be used");
    if (!project.empty()) {
        std::error_code ignored;
        const auto asset_folder = fs::weakly_canonical(fs::absolute(project / std::string(runtime::project_assets_folder), ignored), ignored);
        if (where == asset_folder || inside(where, asset_folder))
            return refuse(utf8(folder) + " is inside the project's asset folder, where the package's files would be taken for assets. Choose a folder outside it");
    }
    const auto status = fs::symlink_status(folder, ec);
    if (status.type() == fs::file_type::not_found) return out;
    if (ec || status.type() != fs::file_type::directory) return refuse(utf8(folder) + " is not a folder");
    bool any = false, manifest = false, staging = false;
    for (const auto &entry : fs::directory_iterator(folder, ec)) {
        any = true;
        const auto name = lower(utf8(entry.path().filename()));
        manifest = manifest || name == lower(manifest_file_name);
        staging = staging || name == lower(staging_folder_name);
    }
    if (ec) return refuse(utf8(folder) + " cannot be read");
    if (!any) {
        out.kind = PackageFolder::Kind::Empty;
        return out;
    }
    if (staging)
        return refuse(utf8(folder / std::string(staging_folder_name)) + " is left from a package that did not finish. Delete it, then package again");
    if (!manifest)
        return refuse(utf8(folder) + " has files in it that Package Project did not write. Choose an empty folder, or one a game was packaged into before");
    const auto text = read_text(folder / std::string(manifest_file_name), max_manifest_bytes, std::string(manifest_file_name));
    if (!text) return refuse(text.error().message);
    auto parsed = parse_manifest(text.value());
    if (!parsed) return refuse(utf8(folder / std::string(manifest_file_name)) + " cannot be read (" + parsed.error().message + "). Choose another folder, or empty this one");
    std::set<std::string> owned;
    for (const auto &file : parsed.value().files) owned.insert(lower(file.path));
    // Every folder on the way to a file must be a plain folder, not a link to somewhere else.
    const auto plain_way = [&](const std::string &path) {
        auto at = folder;
        const auto segments = from_utf8(path);
        for (auto part = segments.begin(); part != segments.end() && std::next(part) != segments.end(); ++part) {
            at /= *part;
            std::error_code e;
            const auto type = fs::symlink_status(at, e).type();
            if (type == fs::file_type::not_found) return true;
            if (type != fs::file_type::directory) return false;
        }
        return true;
    };
    for (const auto &file : parsed.value().files) {
        if (!plain_way(file.path)) return refuse(utf8(folder / from_utf8(file.path)) + " is not inside a plain folder of the package");
        const auto type = fs::symlink_status(folder / from_utf8(file.path), ec).type();
        if (type != fs::file_type::not_found && type != fs::file_type::regular)
            return refuse(utf8(folder / from_utf8(file.path)) + " is not a file Package Project wrote");
    }
    for (const auto &path : writes) {
        if (!plain_way(path)) return refuse(utf8(folder / from_utf8(path)) + " cannot be written: a folder on its way is not a plain folder");
        const auto type = fs::symlink_status(folder / from_utf8(path), ec).type();
        if (type != fs::file_type::not_found && !owned.contains(lower(path)))
            return refuse(utf8(folder / from_utf8(path)) + " is in the folder, and Package Project did not write it. Move it away, or choose another folder");
    }
    out.kind = PackageFolder::Kind::Earlier;
    out.manifest = std::move(parsed.value());
    return out;
}

Result<PackageReport> write_package(const PackagePlan &plan, const std::filesystem::path &folder, PackageProgress *progress) {
    if (!plan.ok()) return fail(ErrorCode::InvalidArgument, problems_text(plan.problems));
    const auto writes = plan.paths();
    const auto state = inspect_package_folder(folder, plan.project, writes);
    if (!state.usable()) return fail(ErrorCode::Conflict, state.problem);
    if (progress) {
        progress->done = 0;
        progress->total = plan.bytes;
    }
    std::error_code ec;
    // The folders it makes, the package folder and those above it that were not there either, nearest first.
    std::vector<fs::path> made;
    const auto unmake = [&] {
        std::error_code ignored;
        for (const auto &dir : made) fs::remove(dir, ignored); // Each only when empty.
    };
    if (state.kind == PackageFolder::Kind::Missing) {
        for (auto at = fs::absolute(folder, ec); !ec && !at.empty(); at = at.parent_path()) {
            std::error_code probe;
            if (fs::symlink_status(at, probe).type() != fs::file_type::not_found) break;
            made.push_back(at);
            if (at == at.parent_path()) break;
        }
        fs::create_directories(folder, ec);
        if (ec) {
            unmake();
            return fail(ErrorCode::InvalidState, "cannot make the folder " + utf8(folder) + ": " + ec.message());
        }
    }
    const auto staging = folder / std::string(staging_folder_name);
    if (!fs::create_directory(staging, ec) || ec) {
        unmake();
        return fail(ErrorCode::InvalidState, "cannot write in " + utf8(folder));
    }
    // Until files move into place, a failure takes away what this package made, and leaves the folder as it was.
    const auto undo = [&](Error error) {
        std::error_code ignored;
        fs::remove_all(staging, ignored);
        unmake();
        return error;
    };
    std::vector<ManifestEntry> written;
    const auto staged_pack = staging / from_utf8(plan.pack_name());
    TextureReport textures;
    const auto packed = write_cooked_pack(plan.cook, staged_pack, [&](std::uint64_t bytes) {
        if (progress) progress->done = bytes;
        return !cancelled(progress);
    }, &textures);
    if (!packed) return undo(cancelled(progress) ? cancel_error() : packed.error());
    auto pack_entry = hash_file(staged_pack, plan.pack_name());
    if (!pack_entry) return undo(pack_entry.error());
    written.push_back(std::move(pack_entry.value()));
    if (progress) progress->done = plan.cook.bytes;
    for (const auto &file : plan.files) {
        if (cancelled(progress)) return undo(cancel_error());
        auto entry = write_file(file, staging / from_utf8(file.path), progress);
        if (!entry) return undo(cancelled(progress) ? cancel_error() : entry.error());
        written.push_back(std::move(entry.value()));
    }
    std::ranges::sort(written, {}, &ManifestEntry::path);
    if (cancelled(progress)) return undo(cancel_error());

    // What this package replaces and what it removes must all be free to change: a game running from the folder is not.
    std::set<std::string> keys;
    for (const auto &entry : written) keys.insert(lower(entry.path));
    std::vector<ManifestEntry> stale;
    if (state.manifest)
        for (const auto &old : state.manifest->files)
            if (!keys.contains(lower(old.path))) stale.push_back(old);
    for (const auto &entry : written) {
        const auto target = folder / from_utf8(entry.path);
        if (fs::exists(target, ec) && !replaceable(target))
            return undo(fail(ErrorCode::Conflict, utf8(target) + " cannot be replaced: it is in use, perhaps by the game running from this folder, or it is read-only. Close the game and package again"));
    }
    for (const auto &old : stale) {
        const auto target = folder / from_utf8(old.path);
        if (fs::exists(target, ec) && !replaceable(target))
            return undo(fail(ErrorCode::Conflict, utf8(target) + " cannot be removed: it is in use, perhaps by the game running from this folder, or it is read-only. Close the game and package again"));
    }

    // From here on the folder changes. First the manifest names everything that may be in it, the earlier package's
    // files and this one's, so that whatever happens next, a package into this folder knows them as its own.
    PackageManifest manifest{plan.settings.name, plan.settings.version, false, written};
    for (const auto &old : stale) manifest.files.push_back(old);
    std::ranges::sort(manifest.files, {}, &ManifestEntry::path);
    const auto manifest_file = folder / std::string(manifest_file_name), staged_manifest = staging / "manifest.tmp";
    const auto place_manifest = [&](const PackageManifest &m) -> Result<void> {
        if (auto saved = write_text(staged_manifest, write_manifest(m)); !saved) return saved;
        std::error_code e;
        fs::rename(staged_manifest, manifest_file, e);
        if (e) return fail(ErrorCode::InvalidState, "cannot write " + utf8(manifest_file) + ": " + e.message());
        return {};
    };
    if (auto placed = place_manifest(manifest); !placed) return undo(placed.error());
    const auto unfinished = [&](const std::string &why) {
        std::error_code ignored;
        fs::remove_all(staging, ignored);
        return fail(ErrorCode::InvalidState, "the package in " + utf8(folder) + " is not complete: " + why + ". Package again to finish it");
    };
    for (const auto &entry : written) {
        const auto target = folder / from_utf8(entry.path);
        fs::create_directories(target.parent_path(), ec);
        fs::rename(staging / from_utf8(entry.path), target, ec);
        if (ec) return unfinished(utf8(target) + " cannot be written (" + ec.message() + ")");
    }
    PackageReport report;
    report.folder = folder;
    report.over_earlier = state.kind == PackageFolder::Kind::Earlier;
    for (const auto &old : stale) {
        const auto target = folder / from_utf8(old.path);
        if (!fs::remove(target, ec) && ec) return unfinished(utf8(target) + " cannot be removed (" + ec.message() + ")");
        report.removed.push_back(old.path);
        // And the folders it leaves empty, up to the package folder.
        for (auto parent = target.parent_path(); parent != folder && inside(parent, folder); parent = parent.parent_path()) {
            std::error_code e;
            if (!fs::is_empty(parent, e) || e || !fs::remove(parent, e)) break;
        }
    }
    manifest.complete = true;
    manifest.files = written;
    if (auto placed = place_manifest(manifest); !placed) return unfinished(placed.error().message);
    fs::remove_all(staging, ec);
    report.manifest = std::move(manifest);
    report.unused = plan.cook.unused;
    report.textures = textures;
    report.fixed = plan.cook.fixed;
    for (const auto &entry : report.manifest.files) report.bytes += entry.size;
    report.bytes += write_manifest(report.manifest).size();
    return report;
}

} // namespace engine::package
