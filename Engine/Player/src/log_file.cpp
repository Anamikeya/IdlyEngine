#include <engine/player/log_file.h>
#include <cstdio>
#include <ctime>

namespace engine::player {
namespace {
std::tm local(std::chrono::system_clock::time_point when) {
    const std::time_t t = std::chrono::system_clock::to_time_t(when);
    std::tm parts{};
#ifdef _WIN32
    localtime_s(&parts, &t);
#else
    localtime_r(&t, &parts);
#endif
    return parts;
}
} // namespace

std::string log_file_name(std::chrono::system_clock::time_point when) {
    const auto t = local(when);
    char name[32];
    std::snprintf(name, sizeof name, "%04d-%02d-%02d.log", t.tm_year + 1900, t.tm_mon + 1, t.tm_mday);
    return name;
}

bool LogFile::open(const std::filesystem::path &user_folder, std::string_view first_line) {
    const auto folder = user_folder / "Logs";
    std::error_code error;
    std::filesystem::create_directories(folder, error);
    if (error) return false;
    file_ = folder / log_file_name(std::chrono::system_clock::now());
    out_.open(file_, std::ios::binary | std::ios::app);
    if (!out_) return false;
    write("start", first_line);
    return true;
}

void LogFile::write(std::string_view level, std::string_view text) {
    if (!out_.is_open()) return;
    const auto now = std::chrono::system_clock::now();
    const auto t = local(now);
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000;
    char stamp[32];
    std::snprintf(stamp, sizeof stamp, "%02d:%02d:%02d.%03d ", t.tm_hour, t.tm_min, t.tm_sec, int(ms));
    out_ << stamp << level;
    for (std::size_t i = level.size(); i < 7; ++i) out_ << ' ';
    // One entry a line: a message's own line breaks are indented under it.
    for (const char c : text) {
        if (c == '\r') continue;
        out_ << c;
        if (c == '\n') out_ << "                    ";
    }
    out_ << '\n';
    out_.flush();
}

} // namespace engine::player
