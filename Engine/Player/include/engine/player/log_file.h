#pragma once
// The player's log (Milestone 7, D6): <user folder>\Logs\<date>.log, one a day, each run added to the end. A game that
// cannot write its log still plays.
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>

namespace engine::player {

// "2026-11-07.log", by the local date.
std::string log_file_name(std::chrono::system_clock::time_point);

class LogFile {
public:
    // Opens today's log under <folder>\Logs and writes a line saying the run began. False when it cannot.
    bool open(const std::filesystem::path &user_folder, std::string_view first_line);
    bool is_open() const { return out_.is_open(); }
    const std::filesystem::path &file() const { return file_; }
    // "12:04:31.250 error  The scene ... cannot be read", flushed at once, so a crash keeps what came before it.
    void write(std::string_view level, std::string_view text);

private:
    std::ofstream out_;
    std::filesystem::path file_;
};

} // namespace engine::player
