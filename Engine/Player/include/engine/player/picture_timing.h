#pragma once
// One way of timing pictures for the PC and the phone (Milestone 14, slice 0): the research lab's (AI_Filament), so that the
// engine's numbers and its numbers compare. A running game's frame rate cannot say what a picture costs: the display
// holds it at 60, and the processor's clock follows the load. So the game is played to the ticks asked for, their
// frames are kept, and then the game waits while each is drawn many times in a row, offscreen:
//
//   - a picture's time is that of `lead` + n pictures less that of `lead` pictures, over n: starting and ending a batch
//     cancel out. n is found so that a batch takes about `batch_seconds`.
//   - what is compared takes turns: every round measures each case once, in a new order, so warming up and other
//     programs fall on all of them alike. The median and the middle half of the rounds are said.
//   - at the end twice as many pictures must take twice as long, or the times are not the pictures'.
//
// Three cases of each kept frame: the scene alone, the whole picture, and the whole picture with one object outlined,
// whose difference from the second, round by round, is what the outline costs.
#include <engine/renderer/DesktopRenderer.hpp>
#include <engine/renderer/RenderSnapshot.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <random>
#include <string>
#include <string_view>
#include <vector>

namespace engine::player {

struct PictureTimingOptions {
    std::vector<std::uint64_t> ticks; // When a frame is kept, ascending.
    std::size_t rounds = 15;
    double batch_seconds = 0.12;
    unsigned lead = 4;
    std::size_t checks = 5;           // Of twice the pictures, for each case.
    unsigned fewest = 10, most = 300; // Pictures in a batch, besides the lead.
    std::uint32_t seed = 20261227;    // Of the rounds' orders.
};

// The least, the middle half, and the most of some values; all 0 for none.
struct Spread { double least = 0, low = 0, median = 0, high = 0, most = 0; };
Spread spread_of(std::vector<double> values);

class PictureTiming {
public:
    // Draws a frame's picture `count` times; DesktopRenderer::time_pictures with the host's window and UI.
    using Measure = std::function<renderer::PictureBatch(const renderer::FrameSnapshot &, renderer::PicturePart, unsigned count)>;
    struct Case {
        std::string name; // "scene", "whole" or "outlined".
        std::size_t view = 0;
        renderer::PicturePart part = renderer::PicturePart::Scene;
        unsigned count = 0;                 // Pictures in a batch.
        std::vector<double> ms, thread_ms;  // A picture's, by round.
        std::vector<double> twice;          // How much longer twice the pictures took, by check: 2 is right.
    };

    explicit PictureTiming(PictureTimingOptions);
    // The game's frame at a tick; kept when it is the first at or after the next tick asked for.
    void offer(const renderer::Frame &, std::uint64_t tick);
    // All frames are kept and the cases are not yet measured: the game waits, and the host calls step() each time round its
    // loop. One step is a fraction of a second, so the host still hears its events.
    bool measuring() const { return views_.size() == options_.ticks.size() && !done_; }
    bool done() const { return done_; }
    void step(const Measure &);

    const std::vector<Case> &cases() const { return cases_; }
    // What the outline adds to a whole picture of a view, ms, by round. Empty when the view has nothing to outline.
    std::vector<double> outline_ms(std::size_t view) const;
    // The results in words, a line each: `scene_size` and `window_size` such as "984x432".
    std::vector<std::string> lines(std::string_view scene_size, std::string_view window_size) const;

private:
    struct View { std::uint64_t tick = 0; renderer::Frame plain, outlined; };
    void begin();
    double one(const Measure &, const Case &, unsigned count, double *thread_ms = nullptr) const;
    const renderer::FrameSnapshot &frame_of(const Case &) const;
    PictureTimingOptions options_;
    std::vector<View> views_;
    std::vector<Case> cases_;
    std::vector<std::size_t> order_; // What is left of this round.
    std::mt19937 random_;
    std::size_t calibrated_ = 0, rounds_done_ = 0, checks_done_ = 0;
    bool done_ = false;
};

} // namespace engine::player
