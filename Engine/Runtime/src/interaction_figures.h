#pragma once
// How interactions are seen (Milestone 14, slice 2b): their clips on the action layer, palms on grips, and feet that stay
// where they are set down. It reads what gameplay::Interactions says of each tick and never the other way round, so a run
// is the same without it. The movements are those of slice 1c's proof, taken from the character's file and not from one rig.
#include <engine/animation/character_rig.h>
#include <engine/gameplay/interactions.h>
#include <engine/runtime/play_session.h>
#include <engine/runtime/scene_view.h>
#include <array>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <tuple>
#include <vector>

namespace engine::runtime {

// The entity whose animator shows a character: itself, else the first under it; 0 for none.
EntityId animated_entity(const Scene &, EntityId character);

class InteractionFigures {
public:
    InteractionFigures(PlaySession &run, GameContent &content);
    ~InteractionFigures();
    // Grips that the scene's characters cannot reach from where they stand for them.
    std::vector<gameplay::InteractionProblem> check();
    // After physics and before the animators are posed.
    void tick();
    // Left, right: the foot of somebody who is held stands where it was set down, and is not on a step or off the floor.
    std::array<bool, 2> feet_down(EntityId character) const;
    std::optional<BodyFit> body_fit(EntityId character);
    // Where a held thing is drawn, `alpha` of the way from the last tick to this one; nothing for one that is not held, or that
    // nobody can be seen holding: it is where the scene has it then.
    std::optional<SceneView::Held> held(EntityId thing, double alpha) const;
    bool holding() const { return !shown_.empty(); }

private:
    struct Shown;
    struct Body;
    struct Figure;
    std::shared_ptr<const Body> body_of(EntityId character, EntityId animator);
    void draw(EntityId actor, Figure &);
    void carry(EntityId actor, Figure &, std::size_t hand, const gameplay::InteractionPicture &);
    // Where what is read is, in the character's own space from its feet, and where a hand has it.
    std::array<double, 16> before_chest(const Figure &, const gameplay::InteractionPicture &) const;
    void before_eyes(EntityId actor, Figure &, const gameplay::InteractionPicture &);
    // Whether nothing stands where a thing would be, the character and what they hold apart; `more` metres of air to each side.
    bool room_for(EntityId actor, EntityId thing, const std::array<double, 16> &world, double more) const;
    Shown &shown(EntityId thing);
    PlaySession &run_;
    GameContent &content_;
    std::map<EntityId, Figure> figures_;
    std::map<EntityId, Shown> shown_; // By thing.
    std::map<EntityId, std::shared_ptr<const Body>> bodies_; // By character: two with the same file may differ in size, or in who plays them.
    std::set<std::tuple<const void *, const void *, std::string>> told_; // What does not fit, once for each file and model.
};

} // namespace engine::runtime
