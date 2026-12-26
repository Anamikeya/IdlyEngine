// The placements of an instance set (Milestone 12, slice 2a): blocks that copies share and no change writes to.
#include "Checks.hpp"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <iterator>
#include <utility>
namespace engine {
namespace {
// No two numberings of any list are the same.
std::uint64_t new_numbering() {
    static std::atomic<std::uint64_t> next{1};
    return next.fetch_add(1, std::memory_order_relaxed);
}
} // namespace
std::shared_ptr<const InstanceList::Block> InstanceList::make_block(std::vector<Transform> items) {
    auto block = std::make_shared<Block>();
    const auto place = [&](const auto &found) { return static_cast<std::size_t>(found - items.begin()); };
    block->invalid = place(std::ranges::find_if(items, [](const Transform &t) { return !detail::check_transform(t); }));
    block->mirrored = place(std::ranges::find_if(items, [](const Transform &t) { return !(t.scale.x > 0 && t.scale.y > 0 && t.scale.z > 0); }));
    for (const auto &t : items)
        for (const double v : {t.position.x, t.position.y, t.position.z, t.scale.x, t.scale.y, t.scale.z})
            block->reach = std::max(block->reach, std::abs(v));
    block->items = std::move(items);
    return block;
}
void InstanceList::push(std::vector<Part> &parts, std::shared_ptr<const Block> block) {
    // Two neighbours that fit in one block become one, so removing never leaves many blocks of few.
    if (!parts.empty() && parts.back().block->items.size() + block->items.size() <= block_size) {
        std::vector<Transform> both;
        both.reserve(parts.back().block->items.size() + block->items.size());
        both.insert(both.end(), parts.back().block->items.begin(), parts.back().block->items.end());
        both.insert(both.end(), block->items.begin(), block->items.end());
        parts.pop_back();
        block = make_block(std::move(both));
    }
    const std::size_t begin = parts.empty() ? 0 : parts.back().end;
    const std::size_t end = begin + block->items.size();
    parts.push_back({std::move(block), end});
}
void InstanceList::take(std::vector<Part> parts) {
    parts_ = parts.empty() ? nullptr : std::make_shared<const std::vector<Part>>(std::move(parts));
}
InstanceList::InstanceList(std::span<const Transform> placements) {
    append(placements);
}
const Transform &InstanceList::operator[](std::size_t index) const {
    const auto part = std::ranges::upper_bound(*parts_, index, {}, &Part::end);
    return part->block->items[index - (part->end - part->block->items.size())];
}
void InstanceList::append(std::span<const Transform> more) {
    if (more.empty())
        return;
    if (empty())
        numbering_ = new_numbering();
    auto parts = parts_ ? *parts_ : std::vector<Part>{};
    if (!parts.empty() && parts.back().block->items.size() < block_size) {
        const auto &last = parts.back().block->items;
        const auto fits = std::min(more.size(), block_size - last.size());
        std::vector<Transform> filled;
        filled.reserve(last.size() + fits);
        filled.insert(filled.end(), last.begin(), last.end());
        filled.insert(filled.end(), more.begin(), more.begin() + std::ptrdiff_t(fits));
        more = more.subspan(fits);
        parts.pop_back();
        push(parts, make_block(std::move(filled)));
    }
    for (; !more.empty(); more = more.subspan(std::min(more.size(), block_size))) {
        const auto some = more.first(std::min(more.size(), block_size));
        push(parts, make_block({some.begin(), some.end()}));
    }
    take(std::move(parts));
}
void InstanceList::remove(std::span<const std::uint32_t> ascending) {
    if (ascending.empty() || !parts_)
        return;
    std::vector<Part> parts;
    parts.reserve(parts_->size());
    std::size_t begin = 0;
    auto next = ascending.begin();
    for (const auto &part : *parts_) {
        auto block = part.block;
        if (next != ascending.end() && *next < part.end) {
            std::vector<Transform> left;
            left.reserve(block->items.size());
            for (std::size_t i = 0; i < block->items.size(); ++i) {
                if (next != ascending.end() && *next == begin + i)
                    ++next;
                else
                    left.push_back(block->items[i]);
            }
            block = left.empty() ? nullptr : make_block(std::move(left));
        }
        begin = part.end;
        if (block)
            push(parts, std::move(block));
    }
    take(std::move(parts));
    numbering_ = empty() ? 0 : new_numbering();
}
void InstanceList::set(std::span<const std::uint32_t> ascending, std::span<const Transform> values) {
    if (ascending.empty() || !parts_)
        return;
    auto parts = *parts_;
    std::size_t begin = 0, at = 0;
    for (auto &part : parts) {
        if (at == ascending.size())
            break;
        if (ascending[at] < part.end) {
            auto items = part.block->items;
            for (; at < ascending.size() && ascending[at] < part.end; ++at)
                items[ascending[at] - begin] = values[at];
            part.block = make_block(std::move(items));
        }
        begin = part.end;
    }
    take(std::move(parts));
}
InstanceList InstanceList::renumbered() const {
    auto copy = *this;
    copy.numbering_ = empty() ? 0 : new_numbering();
    return copy;
}
std::optional<std::size_t> InstanceList::first(std::size_t Block::*place) const noexcept {
    if (parts_)
        for (const auto &part : *parts_)
            if (const auto &block = *part.block; block.*place < block.items.size())
                return part.end - block.items.size() + block.*place;
    return std::nullopt;
}
double InstanceList::reach() const noexcept {
    double most = 0;
    if (parts_)
        for (const auto &part : *parts_)
            most = std::max(most, part.block->reach);
    return most;
}
bool InstanceList::changes_since(const InstanceList &before, std::vector<std::uint32_t> &changed) const {
    if (parts_ == before.parts_)
        return true;
    if (!parts_ || !before.parts_ || !std::ranges::equal(*parts_, *before.parts_, {}, &Part::end, &Part::end))
        return false;
    std::size_t begin = 0;
    for (std::size_t p = 0; p < parts_->size(); ++p) {
        const auto &now = (*parts_)[p], &was = (*before.parts_)[p];
        if (now.block != was.block)
            for (std::size_t i = 0; i < now.block->items.size(); ++i)
                if (!(now.block->items[i] == was.block->items[i]))
                    changed.push_back(static_cast<std::uint32_t>(begin + i));
        begin = now.end;
    }
    return true;
}
std::size_t InstanceList::shared_with(const InstanceList &other) const {
    if (!parts_ || !other.parts_)
        return 0;
    std::vector<const Block *> theirs;
    theirs.reserve(other.parts_->size());
    for (const auto &part : *other.parts_)
        theirs.push_back(part.block.get());
    std::ranges::sort(theirs, std::less<const Block *>{});
    std::size_t count = 0;
    for (const auto &part : *parts_)
        if (std::ranges::binary_search(theirs, part.block.get(), std::less<const Block *>{}))
            count += part.block->items.size();
    return count;
}
bool InstanceList::operator==(const InstanceList &other) const {
    if (parts_ == other.parts_)
        return true;
    if (size() != other.size())
        return false;
    if (empty())
        return true;
    // Side by side: blocks may be cut differently, as after a removal against the same placements read from a file.
    auto a = parts_->begin(), b = other.parts_->begin();
    std::size_t in_a = 0, in_b = 0;
    while (a != parts_->end()) {
        const auto &mine = a->block->items, &theirs = b->block->items;
        const std::size_t count = std::min(mine.size() - in_a, theirs.size() - in_b);
        if (!(a->block == b->block && in_a == in_b) &&
            !std::equal(mine.begin() + std::ptrdiff_t(in_a), mine.begin() + std::ptrdiff_t(in_a + count), theirs.begin() + std::ptrdiff_t(in_b)))
            return false;
        if ((in_a += count) == mine.size()) {
            ++a;
            in_a = 0;
        }
        if ((in_b += count) == theirs.size()) {
            ++b;
            in_b = 0;
        }
    }
    return true;
}
} // namespace engine
