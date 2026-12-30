#pragma once
// A scene's assets loaded a few at a time (Milestone 14, slice 6c), so that a host can draw a loading screen between the
// steps. It only fills the content's own caches, by the calls a run and its frames make later: started from the same
// scene with nothing loaded, with some of it or with all of it, a run is the same. Owner thread only, as GameContent.
//
// First the small text files that name others are read (materials, effects, object files), which gives the list its length;
// then models, what is made of them, and images. What scripts bring in later is not known here and loads when it is used.
#include <engine/assets/asset_types.h>
#include <engine/runtime/game_content.h>
#include <engine/scene/Scene.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <set>
#include <string>
#include <tuple>
#include <vector>

namespace engine::runtime {

class ContentLoading {
public:
    // The content outlives this; the scene is only read here.
    ContentLoading(const GameContent &, const SceneSnapshot &);
    // Loads the next ones until `budget` is used up, at least one. True once there is nothing left.
    bool step(std::chrono::nanoseconds budget);
    bool done() const { return read_ == names_.size() && loaded_ == items_.size(); }
    // How far it is, 0 to 1, by the size of the files; never less than it was.
    double fraction() const;
    // The assets there are to load, as far as they are known: files not read yet may name more.
    std::size_t size() const { return names_.size() + models_.size() + made_.size() + textures_.size() + rest_.size() + items_.size(); }
    // The one that took longest so far: no step can be shorter.
    struct Slowest {
        std::string what;
        std::chrono::nanoseconds took{0};
    };
    const Slowest &slowest() const { return slowest_; }

private:
    struct Item {
        std::string what;
        std::uint64_t weight = 0;
        std::function<void()> load;
    };
    // An asset by its reference, once.
    void add(std::vector<Item> &to, const AssetRef &, assets::AssetType, const char *kind, std::function<void()> load);
    void add_texture(const assets::MaterialTexture &);
    void run(Item &);
    // Makes items_ of what was found, once names_ are read: before the first step when the scene has none.
    void list();

    const GameContent &content_;
    std::vector<Item> names_;                                                           // The files that name others.
    std::vector<Item> models_, made_, textures_, rest_;                                  // Found so far, in the order they load.
    std::vector<Item> items_;                                                           // All of those, once names_ are read.
    std::set<std::tuple<std::uint64_t, std::string, assets::AssetType, std::string>> known_;
    std::size_t read_ = 0, loaded_ = 0;
    std::uint64_t weight_ = 0, weight_loaded_ = 0;
    Slowest slowest_;
};

} // namespace engine::runtime
