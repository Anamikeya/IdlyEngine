#pragma once
// A room of interactive things for the tests of the flow (Milestone 14, slice 2b): object files as text, a character on the real
// game and physics, and the input of somebody who presses keys. No window, no clips: their lengths come from a table here.

#include "engine/gameplay/interactions.h"
#include "engine/test/test.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace engine::test {

inline constexpr const char* chair_text = R"(ENGINE_OBJECT 1
name "Chair"
state spot tucked out near
pose self spot tucked at 0 0 0
pose self spot out at 0 0 -0.65 time 1.0
pose self spot near at 0 0 -0.15 time 0.9
point back at 0 0 -0.62 yaw 0
point rail at 0 0.85 -0.22
point front at 0 0 0.62 yaw 0
point left at 0.62 0 0.05 yaw 0
point right at -0.62 0 0.05 yaw 0
point seat at 0 0 0.33 yaw 0
point eye at 0 1.15 0.05
action sit "Sit"
  kind stay
  first pull
  stand front left right
  hold seat
  posture sitting
  enter "Sitting_Enter"
  set spot near at 0.9
  loop "Sitting_Idle_Loop"
  after spot out
  leave "Sitting_Exit"
  exit front left right
action rest "Lean back"
  from sitting
  kind once
  enter "Lean"
action pull "Pull out"
  when spot tucked
  stand back
  enter reach
  hand any rail
  set spot out at touch
action push "Push in"
  when spot out
  stand back
  enter reach
  hand any rail
  set spot tucked at touch
)";
inline constexpr const char* drawer_text = R"(ENGINE_OBJECT 1
name "Drawer"
state drawer closed open
state lock unlocked locked
part tray "Tray"
pose tray drawer closed at 0 0 0
pose tray drawer open at 0 0 0.30 time 0.4
point front on tray at 0 0 0.72 yaw 180
point grip on tray at 0 0 0.02
action open "Open"
  when drawer closed and lock unlocked
  stand front
  enter reach
  hand any grip
  set drawer open at touch
action close "Close"
  when drawer open
  stand front
  enter reach
  hand any grip
  set drawer closed at touch
action try "Open"
  when drawer closed and lock locked
  stand front
  enter reach
  hand any grip
  say "It is locked."
)";
inline constexpr const char* sofa_text = R"(ENGINE_OBJECT 1
name "Sofa"
point left_front at 0.45 0 0.85 yaw 0
point right_front at -0.45 0 0.85 yaw 0
point left_seat at 0.45 0 0.40 yaw 0
point right_seat at -0.45 0 0.40 yaw 0
point pillow at 0 0.02 0.40 yaw 90
action sit_left "Sit"
  kind stay
  from standing lying
  stand left_front
  hold left_seat
  posture sitting
  enter "Sitting_Enter"
  loop "Sitting_Idle_Loop"
  leave "Sitting_Exit"
  exit left_front
action sit_right "Sit"
  kind stay
  stand right_front
  hold right_seat
  posture sitting
  enter "Sitting_Enter"
  loop "Sitting_Idle_Loop"
  leave "Sitting_Exit"
  exit right_front
action lie "Lie down"
  kind stay
  from sitting
  hold pillow
  posture lying
  loop "Lie"
  exit left_front right_front
)";
// A shelf's lamp for the hands alone, and a plaque that is read as long as one likes.
inline constexpr const char* plaque_text = R"(ENGINE_OBJECT 1
name "Plaque"
state lamp dark lit
state shown no yes
point knob at 0 1.0 0.1
action read "Read"
  kind stay
  from standing sitting
  uses hands
  reach 3
  hand left knob
  set shown yes at 0.3
  loop "Read"
  leave "Lower"
  after shown no
action light "Light"
  from standing sitting
  uses hands
  reach 3
  enter reach
  hand any knob
  when lamp dark
  set lamp lit at touch
)";
// A door a metre wide. Its leaf's own place is the hinge; it opens towards +Z, and there is a point to stand on each side.
inline constexpr const char* door_text = R"(ENGINE_OBJECT 1
name "Door"
state door closed open
part leaf "Leaf"
pose leaf door closed at 0 0 0
pose leaf door open at 0 0 0 rot 0 -90 0 time 1.7
point near on leaf at 0.42 0 0.42 yaw 180
point far on leaf at 0.42 0 -0.42 yaw 0
point handle_near on leaf at 0.88 1.0 0.06
point handle_far on leaf at 0.88 1.0 -0.06
action open "Open"
  when door closed
  stand near far
  enter reach
  hand any handle_near handle_far
  set door open at touch
action close "Close"
  when door open
  stand near far
  enter reach
  hand any handle_near handle_far
  set door closed at touch
)";
inline constexpr const char* switch_text = R"(ENGINE_OBJECT 1
name "Switch"
state light off on
point front at 0 0 0.45 yaw 180
point button at 0 1.0 0.02
action on "Light on"
  when light off
  stand front
  enter reach
  hand any button
  set light on at touch
action off "Light off"
  when light on
  stand front
  enter reach
  hand any button
  set light off at touch
)";
inline constexpr const char* lamp_text = R"(ENGINE_OBJECT 1
name "Lamp"
state light off on
part glow "Glow"
part dark "Dark"
show glow light on
show dark light off
)";
inline constexpr const char* table_text = R"(ENGINE_OBJECT 1
name "Table"
point edge at 0.4 0 0.80 yaw 0
point on_top at 0.4 0.30 0.55 yaw 0
action sit "Sit on the table"
  kind stay
  when clear 0.4 0.90 0.20 size 0.5 0.28 0.4
  stand edge
  hold on_top
  posture sitting
  enter "Sitting_Enter"
  loop "Sitting_Idle_Loop"
  leave "Sitting_Exit"
  exit edge
)";
inline constexpr const char* hero_text = R"(ENGINE_OBJECT 1
character "Hero"
upper_body "spine"
arm left "up.L" "fore.L" "hand.L" bend -1 0 0 palm 0 0.1 0 fingers 0 1 0 faces 1 0 0
mirror ".L" ".R"
reach low 0.00 to 0.70 "Crouch" left touch 0.40
reach mid 0.70 to 1.10 "PickUp_Table" left touch 0.28
state hands clean dirty
posture sitting camera 1.15 cone 100 pitch 60
posture lying camera 0.60 cone 90 pitch 80
)";

inline Transform placed(double x, double y, double z, double yaw_degrees = 0)
{
	Transform t;
	t.position = {x, y, z};
	const double half = yaw_degrees * 3.14159265358979323846 / 360;
	t.rotation = {0, std::sin(half), 0, std::cos(half)};
	return t;
}

struct Room {
	Scene scene;
	commands::CommandBus bus{scene, 0};
	commands::Context context{"test", 3};
	std::unique_ptr<physics::ScenePhysics> world;
	std::unique_ptr<gameplay::Game> game;
	std::unique_ptr<gameplay::Interactions> acts;
	std::map<std::string, std::string> files;
	std::map<std::string, std::shared_ptr<const assets::ObjectData>> read;
	std::map<std::string, double> clips{{"Sitting_Enter", 1.3}, {"Sitting_Idle_Loop", 2.0}, {"Sitting_Exit", 1.03}, {"PickUp_Table", 0.87}, {"Crouch", 1.2},
		{"Lean", 0.8}, {"Lie", 2.0}, {"Read", 1.0}, {"Lower", 0.4}};
	std::set<EntityId> fallen;
	EntityId hero = 0;
	double push = 0; // The stick, forward.
	std::string scene_name = "Scenes/room";
	double speed = 0; // m/s the characters walk at; 0: as a character_mover does unless told.
	double health = 0; // Of who is made from here on; 0: none.
	bool stays_dead = false; // Killed, they fall and stay, as with a ragdoll; else the rules remove them.

	// `legs`: the hero's file says where they are, so that each step is waited for until the feet are down.
	explicit Room(bool legs = false)
	{
		files = {{"chair.object", chair_text}, {"drawer.object", drawer_text}, {"sofa.object", sofa_text}, {"plaque.object", plaque_text}, {"hero.object", hero_text}, {"door.object", door_text},
			{"switch.object", switch_text}, {"lamp.object", lamp_text}, {"table.object", table_text}};
		if (legs) {
			files["hero.object"] += "leg left \"thigh.L\" \"shin.L\" \"foot.L\" \"toe.L\" bend -1 0 0 stand \"Idle\"\n";
			clips["Idle"] = 2.0;
		}
		auto created = physics::ScenePhysics::create();
		ENGINE_REQUIRE(static_cast<bool>(created));
		world = std::make_unique<physics::ScenePhysics>(std::move(created.value()));
		world->set_simulation_enabled(true);
		box("Floor", placed(0, -0.5, 0), {15, 0.5, 15});
	}

	EntityId add(const std::string& name, const Transform& t, Components c = {}, EntityId parent = 0)
	{
		auto made = bus.execute(context, bus.revision(), commands::Command(commands::CreateEntity{name, t, parent, 0, std::move(c)}));
		if (!made) {
			std::fprintf(stderr, "%s\n", made.error().message.c_str());
		}
		ENGINE_REQUIRE(static_cast<bool>(made));
		return made.value().created.front();
	}
	static ColliderComponent solid(Vec3 half, Vec3 middle = {})
	{
		ColliderComponent c;
		c.half_extents = half;
		c.center = middle;
		return c;
	}
	EntityId box(const std::string& name, const Transform& t, Vec3 half)
	{
		Components c;
		c.colliders = {solid(half)};
		return add(name, t, c);
	}
	static InteractComponent uses(const std::string& file, const std::string& key)
	{
		InteractComponent i;
		i.object = {std::hash<std::string>{}(file) | 1, file};
		i.key = key;
		return i;
	}
	static RigidBodyComponent kinematic()
	{
		RigidBodyComponent b;
		b.kind = BodyKind::Kinematic;
		return b;
	}
	EntityId chair(const std::string& key, const Transform& t)
	{
		Components c;
		c.interact = uses("chair.object", key);
		c.body = kinematic();
		c.colliders = {solid({0.22, 0.23, 0.22}, {0, 0.23, 0}), solid({0.22, 0.2, 0.02}, {0, 0.66, -0.20})};
		return add(key, t, c);
	}
	EntityId drawer(const std::string& key, const Transform& t, bool locked = false)
	{
		Components c;
		c.interact = uses("drawer.object", key);
		if (locked) {
			c.interact->states = {{"lock", "locked"}};
		}
		c.colliders = {solid({0.4, 0.45, 0.25}, {0, 0.45, -0.25})};
		const EntityId chest = add(key, t, c);
		Components tray;
		tray.body = kinematic();
		tray.colliders = {solid({0.3, 0.08, 0.2}, {0, 0, -0.21})};
		add("Tray", placed(0, 0.75, 0.0), tray, chest);
		return chest;
	}
	EntityId sofa(const std::string& key, const Transform& t)
	{
		Components c;
		c.interact = uses("sofa.object", key);
		c.colliders = {solid({0.95, 0.22, 0.40}, {0, 0.22, 0})};
		return add(key, t, c);
	}
	EntityId plaque(const std::string& key, const Transform& t)
	{
		Components c;
		c.interact = uses("plaque.object", key);
		return add(key, t, c);
	}
	// In a wall along x, too long to walk round, with the opening from the hinge to a metre right of it. Gives the leaf.
	EntityId leaf = 0;
	EntityId door(const std::string& key, const std::string& start = {})
	{
		box("Wall", placed(-6, 1.25, 0), {6, 1.25, 0.05});
		box("Wall", placed(7, 1.25, 0), {6, 1.25, 0.05});
		Components c;
		c.interact = uses("door.object", key);
		if (!start.empty()) {
			c.interact->states = {{"door", start}};
		}
		const EntityId frame = add(key, placed(0, 0, 0), c);
		Components panel;
		panel.body = kinematic();
		panel.colliders = {solid({0.49, 1.0, 0.02}, {0.5, 1.02, 0})};
		leaf = add("Leaf", placed(0, 0, 0), panel, frame);
		return frame;
	}
	// The same with a latch on its frame, which is there at once: its pose has no time.
	EntityId latch = 0;
	EntityId latched_door(const std::string& key, const std::string& start = {})
	{
		std::string text = door_text;
		const std::string after = "part leaf \"Leaf\"\n";
		text.insert(text.find(after) + after.size(), "part latch \"Latch\"\npose latch door open at 0 0 0.5\n");
		files["door.object"] = text;
		const EntityId frame = door(key, start);
		latch = add("Latch", placed(1, 1, 0), {}, frame);
		return frame;
	}
	EntityId light_switch(const std::string& key, const Transform& t)
	{
		Components c;
		c.interact = uses("switch.object", key);
		return add(key, t, c);
	}
	EntityId lamp(const std::string& key, const std::string& follows, const Transform& t)
	{
		Components c;
		c.interact = uses("lamp.object", key);
		if (!follows.empty()) {
			c.interact->links = {{"light", follows, "light"}};
		}
		const EntityId lamp = add(key.empty() ? "Lamp" : key, t, c);
		Components glow;
		glow.light = LightComponent{};
		add("Bulb", placed(0, 0, 0), {}, add("Glow", placed(0, 0, 0), glow, lamp));
		add("Dark", placed(0, 0, 0), {}, lamp);
		return lamp;
	}
	EntityId table(const std::string& key, const Transform& t)
	{
		Components c;
		c.interact = uses("table.object", key);
		c.colliders = {solid({0.7, 0.375, 0.4}, {0, 0.375, 0})};
		return add(key, t, c);
	}
	// The world place of a point of the leaf.
	[[nodiscard]] Vec3 on_leaf(double x, double z) const
	{
		const auto m = scene.world_transform(leaf)->matrix;
		return {m[0] * x + m[8] * z + m[12], 0, m[2] * x + m[10] * z + m[14]};
	}
	// How far the leaf has turned from shut, in degrees.
	[[nodiscard]] double turned_by() const
	{
		const Vec3 along = on_leaf(1, 0);
		return std::atan2(along.z, along.x) * 180 / 3.14159265358979323846;
	}
	bool first_person = false; // Before the first person is made: a `player` with its eye.
	EntityId person(const std::string& name, const Transform& t)
	{
		Components c;
		c.body = kinematic();
		ColliderComponent capsule;
		capsule.shape = ColliderShape::Capsule;
		capsule.radius = 0.3;
		capsule.half_height = 0.6;
		capsule.center = {0, 0.9, 0};
		c.colliders = {capsule};
		if (first_person && !hero) {
			c.behaviors = {{"player", {{"walk_speed", 1.5}}}};
		} else {
			c.behaviors = {{"character_mover", {{"input", hero ? 0.0 : 1.0}}}};
			if (speed > 0) c.behaviors[0].values.emplace_back("speed", speed);
		}
		if (health > 0) c.behaviors.push_back({"health", {{"max", health}}});
		if (stays_dead) {
			c.mesh = MeshComponent{};
			c.mesh->mesh_asset = {1, "hero.glb"};
			c.ragdoll = RagdollComponent{};
			c.ragdoll->trigger = RagdollTrigger::OnDeath;
		}
		c.interact = uses("hero.object", name);
		const EntityId id = add(name, t, c);
		hero = hero ? hero : id;
		return id;
	}

	void begin()
	{
		if (hero) {
			Components c;
			c.camera = CameraComponent{};
			if (first_person) {
				add("Eye", placed(0, 1.62, 0), c, hero);
			} else {
				c.behaviors = {{"third_person_camera", {{"target", double(hero)}}}};
				add("Eye", placed(0, 2, 5), c);
			}
		}
		ENGINE_REQUIRE(static_cast<bool>(world->sync(scene)));
		game = gameplay::Game::create(scene, bus, *world, std::chrono::nanoseconds{16'666'667});
		if (game) {
			for (const auto& issue : game->setup_issues()) {
				std::fprintf(stderr, "game: %s\n", issue.c_str());
			}
			game->start();
		}
		gameplay::InteractionSetup setup;
		setup.scene = scene_name;
		setup.object = [this](const AssetRef& file, std::string& problem) -> std::shared_ptr<const assets::ObjectData> {
			if (const auto known = read.find(file.path); known != read.end()) {
				return known->second;
			}
			const auto text = files.find(file.path);
			if (text == files.end()) {
				problem = "there is no " + file.path;
				return nullptr;
			}
			auto parsed = assets::parse_object(text->second);
			if (!parsed) {
				problem = parsed.error().message;
				return nullptr;
			}
			return read[file.path] = std::make_shared<const assets::ObjectData>(std::move(parsed.value()));
		};
		setup.clip_seconds = [this](EntityId, const std::string& clip) -> std::optional<double> {
			if (first_person) return 0.0; // A player nobody sees has no clips.
			const auto known = clips.find(clip);
			return known == clips.end() ? std::nullopt : std::optional(known->second);
		};
		setup.fallen = [this](EntityId id) { return fallen.contains(id); };
		acts = std::make_unique<gameplay::Interactions>(scene, bus, *world, game.get(), std::move(setup));
	}

	// As a play session ticks it.
	void tick(int count = 1)
	{
		for (int i = 0; i < count; ++i) {
			gameplay::InputFrame input;
			input.move_y = float(push);
			game->set_input(input);
			game->pre_physics();
			acts->tick(input);
			game->move_characters();
			ENGINE_REQUIRE(static_cast<bool>(world->fixed_update(std::chrono::nanoseconds{16'666'667}, scene, bus, context)));
			game->post_physics();
			acts->after_tick();
		}
	}
	// A new push of the stick, let go again.
	void nudge()
	{
		push = 1;
		tick();
		push = 0;
	}
	[[nodiscard]] gameplay::InteractionActor who(EntityId id = 0) const { return acts->actor(id ? id : hero); }
	[[nodiscard]] gameplay::InteractionStep step(EntityId id = 0) const { return who(id).body.step; }
	// Ticks until the body is at a step; -1 after `most`.
	int until(gameplay::InteractionStep wanted, int most = 900, EntityId id = 0)
	{
		for (int n = 0; n <= most; ++n) {
			if (step(id) == wanted) {
				return n;
			}
			tick();
		}
		return -1;
	}
	[[nodiscard]] bool idle(EntityId id = 0) const
	{
		const auto now = who(id);
		return !now.body.object && !now.hands.object;
	}
	int until_idle(int most = 900, EntityId id = 0)
	{
		for (int n = 0; n <= most; ++n) {
			if (idle(id)) {
				return n;
			}
			tick();
		}
		return -1;
	}
	[[nodiscard]] std::size_t held_by(EntityId id) const
	{
		return std::size_t(std::ranges::count(acts->reservations(), id, &gameplay::InteractionReservation::actor));
	}
	[[nodiscard]] std::string state(const std::string& key, const std::string& name) const { return acts->state(acts->find(key), name).value_or("?"); }
	[[nodiscard]] gameplay::CharacterStatus status(EntityId id = 0) const { return game->character_status(id ? id : hero).value_or(gameplay::CharacterStatus{}); }
	// The rule after everything: free, where there is room, and nothing kept for it.
	[[nodiscard]] std::string wrong(EntityId id = 0) const
	{
		id = id ? id : hero;
		const auto now = who(id);
		if (!idle(id)) return "it still does something: " + std::string(to_string(now.body.step)) + " and " + to_string(now.hands.step);
		if (held_by(id)) return "something is still reserved: " + acts->reservations().front().name;
		if (now.posture != "standing") return "its posture is " + now.posture;
		if (status(id).control != gameplay::CharacterControl::Free) return "it is still held or guided";
		if (!game->character_fits(id, status(id).place)) return "it was let go where it has no room";
		return {};
	}
};

} // namespace engine::test
