#pragma once
// The `expect` lines of an input file, read and looked at by what script tests have for theirs (script_test.cpp).
#include <engine/player/headless.h>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace engine::player {

// What follows "expect" in `tick 70: expect ...`; a check decided after `last_tick` is refused.
Result<TestCheck> read_check(const TickLine &when, std::string_view text, std::uint64_t last_tick);
// "; did you mean "Player"?" for the nearest of the names, or nothing when none is close.
std::string did_you_mean(std::string_view name, const std::vector<std::string> &names);

// Why there is no object of this key.
std::string no_object(const gameplay::Interactions &, const Scene &, const std::string &key);

class InputChecks {
public:
    // `message` is told what the game says, which the checks have to hear first.
    InputChecks(PlayerGame &, const std::vector<TestCheck> &, std::function<void(const std::string &)> message);
    ~InputChecks();
    // After each tick, and with 0 before the first: "line 12: tick 60: expected ...; it was ..." for the first check that failed.
    std::string after(std::uint64_t tick);
    std::string undecided(); // At the end.

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace engine::player
