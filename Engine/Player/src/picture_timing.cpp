#include <engine/player/picture_timing.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <memory>
#include <numeric>
#include <utility>

namespace engine::player {
namespace {
// The frame with the object nearest to the middle of the picture outlined, or null when nothing can be.
renderer::Frame with_an_outline(const renderer::FrameSnapshot &frame) {
    const auto &view = frame.camera.view.matrix;
    std::size_t best = frame.objects.size();
    double least = std::numeric_limits<double>::max();
    for (std::size_t i = 0; i < frame.objects.size(); ++i) {
        const auto &object = frame.objects[i];
        if (object.instances || object.crowd) continue;
        const auto &m = object.world.matrix;
        const auto along = [&](std::size_t row) { return view[row] * m[12] + view[4 + row] * m[13] + view[8 + row] * m[14] + view[12 + row]; };
        const double depth = -along(2);
        if (depth < 0.5) continue;
        if (const double off = std::hypot(along(0), along(1)) / depth; off < least) { least = off; best = i; }
    }
    if (best == frame.objects.size()) return nullptr;
    auto copy = std::make_shared<renderer::FrameSnapshot>(frame);
    copy->objects[best].outline = renderer::Outline::Primary;
    return copy;
}
std::string spread_text(const std::vector<double> &values) {
    const auto s = spread_of(values);
    char text[96];
    std::snprintf(text, sizeof text, "%.3f ms (middle half %.3f to %.3f)", s.median, s.low, s.high);
    return text;
}
} // namespace

Spread spread_of(std::vector<double> values) {
    if (values.empty()) return {};
    std::ranges::sort(values);
    const auto at = [&](double p) {
        const double place = p * double(values.size() - 1);
        const auto below = std::size_t(place);
        const auto above = std::min(below + 1, values.size() - 1);
        return values[below] + (values[above] - values[below]) * (place - double(below));
    };
    return {values.front(), at(0.25), at(0.5), at(0.75), values.back()};
}

PictureTiming::PictureTiming(PictureTimingOptions options) : options_(std::move(options)), random_(options_.seed) {
    options_.fewest = std::max(options_.fewest, 1u);
    options_.most = std::max(options_.most, options_.fewest);
    options_.rounds = std::max<std::size_t>(options_.rounds, 1);
    done_ = options_.ticks.empty();
}

void PictureTiming::offer(const renderer::Frame &frame, std::uint64_t tick) {
    if (done_ || !frame || views_.size() >= options_.ticks.size() || tick < options_.ticks[views_.size()]) return;
    views_.push_back({tick, frame, with_an_outline(*frame)});
    if (views_.size() == options_.ticks.size()) begin();
}

void PictureTiming::begin() {
    using renderer::PicturePart;
    for (std::size_t view = 0; view < views_.size(); ++view) {
        cases_.push_back({"scene", view, PicturePart::Scene, 0, {}, {}, {}});
        cases_.push_back({"whole", view, PicturePart::Whole, 0, {}, {}, {}});
        if (views_[view].outlined) cases_.push_back({"outlined", view, PicturePart::Whole, 0, {}, {}, {}});
    }
}

const renderer::FrameSnapshot &PictureTiming::frame_of(const Case &c) const {
    return c.name == "outlined" ? *views_[c.view].outlined : *views_[c.view].plain;
}

// The milliseconds of one picture out of `count`.
double PictureTiming::one(const Measure &measure, const Case &c, unsigned count, double *thread_ms) const {
    const auto &frame = frame_of(c);
    const auto lead = measure(frame, c.part, options_.lead);
    const auto all = measure(frame, c.part, options_.lead + count);
    if (thread_ms) *thread_ms = (all.thread_seconds - lead.thread_seconds) * 1000 / count;
    return (all.seconds - lead.seconds) * 1000 / count;
}

void PictureTiming::step(const Measure &measure) {
    if (!measuring()) return;
    if (calibrated_ < cases_.size()) {
        // The first pictures of a case make shaders and upload assets, and are not looked at.
        auto &c = cases_[calibrated_++];
        (void)one(measure, c, 2);
        const double ms = std::max(one(measure, c, 6), 0.001);
        c.count = unsigned(std::clamp(std::ceil(options_.batch_seconds * 1000 / ms), double(options_.fewest), double(options_.most)));
        return;
    }
    if (rounds_done_ < options_.rounds) {
        if (order_.empty()) {
            order_.resize(cases_.size());
            std::iota(order_.begin(), order_.end(), std::size_t{0});
            std::shuffle(order_.begin(), order_.end(), random_);
        }
        auto &c = cases_[order_.back()];
        order_.pop_back();
        double thread = 0;
        c.ms.push_back(one(measure, c, c.count, &thread));
        c.thread_ms.push_back(thread);
        if (order_.empty()) ++rounds_done_;
        return;
    }
    auto &c = cases_[checks_done_++ % cases_.size()];
    const double once = one(measure, c, c.count), twice = one(measure, c, c.count * 2);
    if (once > 0) c.twice.push_back(2 * twice / once);
    done_ = checks_done_ >= options_.checks * cases_.size();
}

std::vector<double> PictureTiming::outline_ms(std::size_t view) const {
    const std::vector<double> *whole = nullptr, *outlined = nullptr;
    for (const auto &c : cases_) {
        if (c.view != view) continue;
        if (c.name == "whole") whole = &c.ms;
        if (c.name == "outlined") outlined = &c.ms;
    }
    std::vector<double> added;
    if (whole && outlined)
        for (std::size_t i = 0; i < std::min(whole->size(), outlined->size()); ++i) added.push_back((*outlined)[i] - (*whole)[i]);
    return added;
}

std::vector<std::string> PictureTiming::lines(std::string_view scene_size, std::string_view window_size) const {
    std::vector<std::string> out;
    std::vector<double> twice;
    for (const auto &c : cases_) {
        const std::string size(c.part == renderer::PicturePart::Scene ? scene_size : window_size);
        out.push_back("picture tick " + std::to_string(views_[c.view].tick) + " " + c.name + " " + size + ": " + spread_text(c.ms) + ", thread " + spread_text(c.thread_ms) + ", " +
                      std::to_string(c.ms.size()) + " rounds of " + std::to_string(c.count) + " pictures");
        twice.insert(twice.end(), c.twice.begin(), c.twice.end());
    }
    for (std::size_t view = 0; view < views_.size(); ++view)
        if (const auto added = outline_ms(view); !added.empty())
            out.push_back("picture tick " + std::to_string(views_[view].tick) + " the outline adds " + spread_text(added));
    const auto s = spread_of(twice);
    char check[160];
    std::snprintf(check, sizeof check, "picture check: twice the pictures took %.3f times as long (2 is right; middle half %.3f to %.3f of %zu)", s.median, s.low, s.high, twice.size());
    out.push_back(check);
    return out;
}

} // namespace engine::player
