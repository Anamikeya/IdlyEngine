// Milestone 5 slice 3 in the editor, without a window: animators previewed while editing and run in Play, entities
// attached to joints, clip events kept in a model's .meta with undo, and clips from another model. Real Scene,
// CommandBus, asset database and EditorSession; models are GLBs written in memory. Poses never reach the scene (D1).
#include "engine/test/test.h"
#include "../Assets/glb_writer.hpp"

#include <engine/editor/EditorSession.hpp>
#include <engine/editor/PropertyMeta.hpp>

#include <chrono>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <sstream>
#include <string>

using namespace engine;
using namespace engine::editor;
using namespace std::chrono_literals;

namespace {

std::filesystem::path fresh_folder(const std::string& name) {
	const auto folder = std::filesystem::temp_directory_path() / ("engine-animation-" + name);
	std::filesystem::remove_all(folder);
	std::filesystem::create_directories(folder);
	return folder;
}

struct Clip {
	std::string name;
	std::array<float, 3> from, to; // The tip joint's translation at 0 s and 1 s.
};

// The bar from the skinning tests: x 0..1, y 0..2, joint "root" at the origin and "tip" a metre up, bound as they rest.
// Its top row follows the tip. Each clip moves the tip over one second.
assets::AssetId animated_bar(EditorSession& s, const std::filesystem::path& folder, const std::string& file_name, const std::vector<Clip>& clips) {
	engine::test::Glb g;
	const int positions = g.floats({0, 0, 0, 1, 0, 0, 0, 1, 0, 1, 1, 0, 0, 2, 0, 1, 2, 0}, 3, true);
	const int indices = g.u16({0, 1, 3, 0, 3, 2, 2, 3, 5, 2, 5, 4}, 1);
	const int joints = g.u16({0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0}, 4);
	const int weights = g.floats({1, 0, 0, 0, 1, 0, 0, 0, 0.5f, 0.5f, 0, 0, 0.5f, 0.5f, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0}, 4);
	const int binds = g.floats({1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, -1, 0, 1}, 16);
	std::string animations;
	for (const auto& clip : clips) {
		const int times = g.floats({0, 1}, 1, true);
		const int values = g.floats({clip.from[0], clip.from[1], clip.from[2], clip.to[0], clip.to[1], clip.to[2]}, 3);
		animations += std::string(animations.empty() ? "" : ",") + R"({"name":")" + clip.name +
			R"(","channels":[{"sampler":0,"target":{"node":1,"path":"translation"}}],"samplers":[{"input":)" + std::to_string(times) +
			R"(,"output":)" + std::to_string(values) + "}]}";
	}
	const auto bytes = g.build(R"("scene":0,"scenes":[{"nodes":[0,2]}],"nodes":[{"name":"root","children":[1]},{"name":"tip","translation":[0,1,0]},)"
		R"({"name":"bar","mesh":0,"skin":0}],"meshes":[{"primitives":[{"attributes":{"POSITION":)" + std::to_string(positions) +
		R"(,"JOINTS_0":)" + std::to_string(joints) + R"(,"WEIGHTS_0":)" + std::to_string(weights) + R"(},"indices":)" + std::to_string(indices) +
		R"(}]}],"skins":[{"joints":[0,1],"inverseBindMatrices":)" + std::to_string(binds) + "}],\"animations\":[" + animations + "]");
	const auto file = folder / "source" / file_name;
	std::filesystem::create_directories(file.parent_path());
	std::ofstream(file, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
	const auto imported = s.import_asset(file);
	ENGINE_REQUIRE(imported);
	return imported.value().id;
}

const std::vector<Clip> slide_and_hold{{"Slide", {0, 1, 0}, {1, 1, 0}}, {"Hold", {0, 1, 0}, {0, 1, 0}}};

renderer::Frame frame_of(EditorSession& s) {
	const auto f = s.frame(1.5);
	ENGINE_REQUIRE(f);
	return f.value();
}
const renderer::RenderObject& object_of(const renderer::Frame& f, EntityId id) {
	for (const auto& o : f->objects)
		if (o.entity == id) return o;
	ENGINE_REQUIRE(false);
	return f->objects.front();
}
// Where the frame's pose puts the tip joint.
double tip_x(const renderer::Frame& f, EntityId bar) {
	const auto& pose = object_of(f, bar).pose;
	ENGINE_REQUIRE(pose && pose->size() == 2);
	return (*pose)[1][12];
}
Vec3 position(const WorldTransform& w) { return {w.matrix[12], w.matrix[13], w.matrix[14]}; }
void check_near(const Vec3& a, const Vec3& b, double tolerance = 2e-3) {
	ENGINE_CHECK_NEAR(a.x, b.x, tolerance);
	ENGINE_CHECK_NEAR(a.y, b.y, tolerance);
	ENGINE_CHECK_NEAR(a.z, b.z, tolerance);
}
AssetRef ref_of(const EditorSession& s, assets::AssetId id) {
	for (const auto& meta : s.assets())
		if (meta.id == id) return AssetRef{id.value, meta.path};
	ENGINE_REQUIRE(false);
	return {};
}
std::string read_file(const std::filesystem::path& path) {
	std::ifstream in(path, std::ios::binary);
	return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}
// A .animgraph file imported into the project; its reference.
AssetRef graph_asset(EditorSession& s, const std::filesystem::path& folder, const std::string& file_name, const std::string& text) {
	const auto file = folder / "source" / file_name;
	std::filesystem::create_directories(file.parent_path());
	std::ofstream(file, std::ios::binary) << text;
	const auto imported = s.import_asset(file);
	ENGINE_REQUIRE(imported);
	return ref_of(s, imported.value().id);
}
// Holds still until `go`, then slides; no crossfades.
const std::string hold_then_slide = "ENGINE_ANIMGRAPH 1\nparam go bool 0\nblend 0\nstart hold\nstate hold clip \"Hold\" loop 1\n"
                                    "state slide clip \"Slide\" loop 1\ntransition hold slide when go\n";
bool any_problem(const EditorSession& s, const std::string& part) {
	for (const auto& p : s.asset_problems())
		if (p.find(part) != std::string::npos) return true;
	return false;
}
EntityId place(EditorSession& s, assets::AssetId model) {
	const auto placed = s.place_asset_at(model, {0, 0, 0});
	ENGINE_REQUIRE(placed);
	return placed.value().created.front();
}
} // namespace

ENGINE_TEST(a_placed_animated_model_plays_its_first_clip_while_editing_and_never_edits_the_scene) {
	const auto folder = fresh_folder("preview");
	EditorSession s;
	ENGINE_REQUIRE(s.open_project(folder));
	const auto bar = place(s, animated_bar(s, folder, "bar.glb", slide_and_hold));
	const auto animator = s.scene().inspect(bar)->components.animator;
	ENGINE_REQUIRE(animator.has_value());
	ENGINE_CHECK_EQ(animator->clip, std::string("Slide"));
	ENGINE_CHECK(animator->preview);
	s.mark_clean();
	const auto revision = s.scene_revision();
	const auto history = s.history_names().size();
	ENGINE_CHECK_NEAR(tip_x(frame_of(s), bar), 0, 1e-3);
	// Half a second of editing, in uneven frames.
	for (const auto step : {100ms, 150ms, 250ms}) {
		s.update(step);
		(void)frame_of(s);
	}
	ENGINE_CHECK_NEAR(tip_x(frame_of(s), bar), 0.5, 2e-3);
	ENGINE_CHECK_NEAR(s.animation().status(bar)->time, 0.5, 1e-6);
	ENGINE_CHECK_EQ(s.scene_revision(), revision);
	ENGINE_CHECK_EQ(s.history_names().size(), history);
	ENGINE_CHECK(!s.dirty());
	// View > Play Animations off holds every animator still.
	s.view_flags.animations = false;
	(void)frame_of(s);
	s.update(250ms);
	ENGINE_CHECK_NEAR(tip_x(frame_of(s), bar), 0.5, 2e-3);
	// So does the animator's own preview switch, and scrubbing still poses it.
	s.view_flags.animations = true;
	auto still = *animator;
	still.preview = false;
	ENGINE_REQUIRE(s.execute(commands::SetAnimator{bar, still}));
	(void)frame_of(s);
	s.update(250ms);
	ENGINE_CHECK_NEAR(tip_x(frame_of(s), bar), 0.5, 2e-3);
	ENGINE_REQUIRE(s.animation_controls()->set_time(bar, 0.25));
	ENGINE_CHECK_NEAR(tip_x(frame_of(s), bar), 0.25, 2e-3);
	// Its box follows the pose: the top right corner moved from x = 1 to 1.25.
	ENGINE_CHECK_NEAR(s.local_bounds(bar)->second.x, 1.25, 2e-3);
	// The scene file holds the animator and nothing of the pose.
	std::ostringstream out;
	ENGINE_REQUIRE(write_scene(out, s.editor_scene().snapshot()));
	ENGINE_CHECK(out.str().find("ANIMATOR " + std::to_string(bar) + " - \"Slide\" 1 1 0 0") != std::string::npos);
	// Choosing another clip is one undo step and starts it.
	ENGINE_REQUIRE(s.assign_clip(bar, "Hold"));
	ENGINE_CHECK_EQ(std::string(s.history_names().back()), std::string("Play Hold"));
	(void)frame_of(s);
	ENGINE_CHECK_EQ(std::string(s.animation().status(bar)->clip), std::string("Hold"));
	ENGINE_REQUIRE(s.undo());
	(void)frame_of(s);
	ENGINE_CHECK_EQ(std::string(s.animation().status(bar)->clip), std::string("Slide"));
}

ENGINE_TEST(play_mode_animates_with_the_fixed_ticks_and_stop_returns_to_the_preview) {
	const auto folder = fresh_folder("play");
	EditorSession s;
	ENGINE_REQUIRE(s.open_project(folder));
	const auto bar = place(s, animated_bar(s, folder, "bar.glb", slide_and_hold));
	s.view_flags.animations = false; // The editor's own preview stays at the start throughout.
	(void)frame_of(s);
	const auto editor_revision = s.editor_scene().snapshot();
	ENGINE_REQUIRE(s.play());
	(void)frame_of(s);
	// 30 ticks of 1/60 s.
	for (int i = 0; i < 6; ++i) s.update(std::chrono::nanoseconds(5 * EditorSession::fixed_step));
	ENGINE_CHECK_EQ(s.runtime_ticks(), std::uint64_t{30});
	ENGINE_CHECK_NEAR(s.animation().status(bar)->time, 0.5, 1e-6);
	ENGINE_CHECK_NEAR((*s.animation().pose(bar))[1][12], 0.5, 2e-3);
	// The frame is drawn between the last two ticks (Milestone 11), as a moving body is: the update ended on a tick
	// (alpha 0), so it shows where tick 29 left the bar, a tick behind the pose.
	ENGINE_CHECK_NEAR(tip_x(frame_of(s), bar), 29.0 / 60, 2e-3);
	// Gameplay's controls work in Play and touch no scene: a quarter-second crossfade to Hold, 6 ticks in.
	ENGINE_REQUIRE(s.animation_controls()->play(bar, "Hold", 0.25));
	s.update(std::chrono::nanoseconds(5 * EditorSession::fixed_step));
	s.update(std::chrono::nanoseconds(EditorSession::fixed_step));
	const auto fading = *s.animation().status(bar);
	ENGINE_CHECK_EQ(fading.clip, std::string("Hold"));
	ENGINE_CHECK_EQ(fading.fading_from, std::string("Slide"));
	ENGINE_CHECK_NEAR(fading.fade, 0.4, 1e-6);
	for (int i = 0; i < 4; ++i) s.update(std::chrono::nanoseconds(5 * EditorSession::fixed_step));
	ENGINE_CHECK(s.animation().status(bar)->fading_from.empty());
	ENGINE_CHECK_NEAR(tip_x(frame_of(s), bar), 0, 2e-3);
	// Paused, nothing moves; a step advances one tick.
	ENGINE_REQUIRE(s.pause());
	ENGINE_REQUIRE(s.animation_controls()->play(bar, "Slide", 0));
	s.update(250ms);
	ENGINE_CHECK_NEAR(s.animation().status(bar)->time, 0, 1e-9);
	ENGINE_REQUIRE(s.step());
	ENGINE_CHECK_NEAR(s.animation().status(bar)->time, 1.0 / 60, 1e-6);
	ENGINE_REQUIRE(s.stop());
	ENGINE_CHECK(s.editor_scene().snapshot() == editor_revision);
	ENGINE_CHECK_NEAR(tip_x(frame_of(s), bar), 0, 1e-3);
	// A new run starts the clip from the beginning again.
	ENGINE_REQUIRE(s.play());
	(void)frame_of(s);
	ENGINE_CHECK_NEAR(s.animation().status(bar)->time, 0, 1e-9);
	ENGINE_CHECK_EQ(std::string(s.animation().status(bar)->clip), std::string("Slide"));
}

ENGINE_TEST(an_entity_attached_to_a_joint_is_drawn_picked_and_moved_on_it) {
	const auto folder = fresh_folder("attach");
	EditorSession s;
	ENGINE_REQUIRE(s.open_project(folder));
	const auto bar = place(s, animated_bar(s, folder, "bar.glb", slide_and_hold));
	Transform above; above.position = {0, 0.5, 0}; above.scale = {0.2, 0.2, 0.2};
	Components held{MeshComponent{}, {}, {}};
	held.attach = AttachToBoneComponent{"tip"};
	const auto cube = s.execute(commands::CreateEntity{"Held", above, bar, 0, held});
	ENGINE_REQUIRE(cube);
	const auto held_id = cube.value().created.front();
	// Something under the attached entity follows it.
	Transform further; further.position = {0, 1, 0};
	const auto under = s.execute(commands::CreateEntity{"Under", further, held_id, 0, Components{MeshComponent{}, {}, {}}});
	ENGINE_REQUIRE(under);
	const auto under_id = under.value().created.front();
	auto f = frame_of(s);
	// The tip rests a metre up, so the cube is drawn 1.5 m up, and the one under it 0.2 m higher still.
	check_near(position(object_of(f, held_id).world), {0, 1.5, 0});
	check_near(position(object_of(f, under_id).world), {0, 1.7, 0});
	check_near(position(*s.drawn_world(held_id)), {0, 1.5, 0});
	check_near(position(*s.scene().world_transform(held_id)), {0, 0.5, 0}); // The scene is unchanged.
	s.update(500ms);
	f = frame_of(s);
	check_near(position(object_of(f, held_id).world), {0.5, 1.5, 0});
	check_near(position(*s.joint_world(bar, "tip")), {0.5, 1, 0});
	// A click where it is drawn picks it.
	const auto& view = f->camera.view.matrix;
	const auto& projection = f->camera.projection.matrix;
	const auto ndc = [&](Vec3 p) {
		const double vx = view[0] * p.x + view[4] * p.y + view[8] * p.z + view[12], vy = view[1] * p.x + view[5] * p.y + view[9] * p.z + view[13],
					 vz = view[2] * p.x + view[6] * p.y + view[10] * p.z + view[14];
		const double w = projection[3] * vx + projection[7] * vy + projection[11] * vz + projection[15];
		return std::pair<double, double>{(projection[0] * vx + projection[4] * vy + projection[8] * vz + projection[12]) / w,
										 (projection[1] * vx + projection[5] * vy + projection[9] * vz + projection[13]) / w};
	};
	const auto [x, y] = ndc({0.5, 1.5, 0});
	ENGINE_CHECK_EQ(s.pick(*f, x, y), held_id);
	// Moving it where it is drawn keeps it on the joint: its transform is relative to the tip.
	ENGINE_REQUIRE(s.animation_controls()->set_paused(bar, true));
	auto target = *s.drawn_world(held_id);
	target.matrix[12] += 1;
	ENGINE_REQUIRE(s.set_world(held_id, target));
	check_near(s.scene().inspect(held_id)->transform.position, {1, 0.5, 0});
	check_near(position(*s.drawn_world(held_id)), {1.5, 1.5, 0});
	// The same through a gizmo drag.
	s.select(held_id);
	ENGINE_REQUIRE(s.begin_drag("Move"));
	WorldTransform up;
	up.matrix = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0.25, 0, 1};
	ENGINE_REQUIRE(s.update_drag(up));
	ENGINE_REQUIRE(s.end_drag());
	check_near(position(*s.drawn_world(held_id)), {1.5, 1.75, 0});
	check_near(s.scene().inspect(held_id)->transform.position, {1, 0.75, 0});
	// A joint the model does not have leaves it on its parent.
	ENGINE_REQUIRE(s.execute(commands::SetAttachToBone{held_id, AttachToBoneComponent{"nope"}}));
	check_near(position(object_of(frame_of(s), held_id).world), {1, 0.75, 0});
	ENGINE_CHECK(s.joint_world(bar, "nope") == std::nullopt);
}

ENGINE_TEST(clip_events_live_in_the_models_meta_with_undo_and_fire_while_it_plays) {
	const auto folder = fresh_folder("events");
	EditorSession s;
	ENGINE_REQUIRE(s.open_project(folder));
	const auto model = animated_bar(s, folder, "bar.glb", slide_and_hold);
	const auto bar = place(s, model);
	ENGINE_CHECK_EQ(s.clip_source(bar).value, model.value);
	ENGINE_REQUIRE(s.set_clip_events(model, {{"Slide", 0.25f, "step"}, {"Slide", 0.75f, "step"}}));
	ENGINE_CHECK_EQ(std::string(s.history_names().back()), std::string("Edit Clip Events of bar"));
	ENGINE_CHECK_EQ(s.clip_events(model).size(), std::size_t{2});
	const auto meta_file = folder / "Assets" / (ref_of(s, model).path + ".meta");
	ENGINE_CHECK(read_file(meta_file).find("event = 0.25 step \"Slide\"\n") != std::string::npos);
	(void)frame_of(s);
	s.update(500ms);
	ENGINE_REQUIRE(s.animation_events().size() == 1);
	ENGINE_CHECK_EQ(s.animation_events().back().name, std::string("step"));
	ENGINE_CHECK_EQ(s.animation_events().back().entity, bar);
	s.update(400ms);
	ENGINE_CHECK_EQ(s.animation_events().size(), std::size_t{2});
	// Undo and redo put the file back as it was.
	ENGINE_REQUIRE(s.undo());
	ENGINE_CHECK(s.clip_events(model).empty());
	ENGINE_REQUIRE(s.redo());
	ENGINE_CHECK_EQ(s.clip_events(model).size(), std::size_t{2});
	// Bad events and other assets are refused, and nothing is recorded for them.
	const auto steps = s.history_names().size();
	ENGINE_CHECK(!s.set_clip_events(model, {{"Slide", 0.5f, "Bad Name"}}));
	ENGINE_CHECK(!s.set_clip_events(assets::AssetId{12345}, {}));
	ENGINE_REQUIRE(s.set_clip_events(model, s.clip_events(model))); // No change, no step.
	ENGINE_CHECK_EQ(s.history_names().size(), steps);
	ENGINE_REQUIRE(s.play());
	ENGINE_CHECK(!s.set_clip_events(model, {}));
	ENGINE_REQUIRE(s.stop());
	// A fresh session reads them back from the .meta.
	EditorSession other;
	ENGINE_REQUIRE(other.open_project(folder));
	ENGINE_CHECK_EQ(other.clip_events(model).size(), std::size_t{2});
}

ENGINE_TEST(clips_from_another_model_play_by_joint_name_and_problems_are_reported) {
	const auto folder = fresh_folder("sources");
	EditorSession s;
	ENGINE_REQUIRE(s.open_project(folder));
	const auto model = animated_bar(s, folder, "bar.glb", slide_and_hold);
	const auto moves = animated_bar(s, folder, "moves.glb", {{"Wave", {0, 1, 0}, {-1, 1, 0}}});
	const auto bar = place(s, model);
	auto animator = *s.scene().inspect(bar)->components.animator;
	animator.clips = ref_of(s, moves);
	animator.clip = "Wave";
	ENGINE_REQUIRE(s.execute(commands::SetAnimator{bar, animator}));
	(void)frame_of(s);
	ENGINE_CHECK_EQ(s.clip_source(bar).value, moves.value);
	ENGINE_REQUIRE(s.clip_set(bar) != nullptr);
	ENGINE_CHECK_EQ(s.clip_set(bar)->size(), std::size_t{1});
	s.update(500ms);
	ENGINE_CHECK_NEAR(tip_x(frame_of(s), bar), -0.5, 2e-3);
	ENGINE_CHECK(s.asset_problems().empty());
	// An unknown clip rests and says why.
	animator.clip = "Nope";
	ENGINE_REQUIRE(s.execute(commands::SetAnimator{bar, animator}));
	ENGINE_CHECK_NEAR(tip_x(frame_of(s), bar), 0, 1e-3);
	ENGINE_REQUIRE(s.asset_problems().size() == 1);
	ENGINE_CHECK(s.asset_problems()[0].find("no clip 'Nope'") != std::string::npos);
	// An animator on an entity that draws no model says so too.
	Components lonely;
	lonely.animator = AnimatorComponent{};
	ENGINE_REQUIRE(s.execute(commands::CreateEntity{"Lonely", {}, 0, 0, lonely}));
	(void)frame_of(s);
	bool reported = false;
	for (const auto& p : s.asset_problems()) reported = reported || p.find("Animator on 'Lonely'") != std::string::npos;
	ENGINE_CHECK(reported);
}

ENGINE_TEST(bone_lines_show_the_skeleton_as_it_is_drawn) {
	const auto folder = fresh_folder("bones");
	EditorSession s;
	ENGINE_REQUIRE(s.open_project(folder));
	const auto bar = place(s, animated_bar(s, folder, "bar.glb", slide_and_hold));
	(void)frame_of(s);
	auto lines = s.bone_lines(bar);
	ENGINE_REQUIRE(lines.size() == 1);
	check_near(lines[0].from, {0, 0, 0});
	check_near(lines[0].to, {0, 1, 0});
	s.update(500ms);
	(void)frame_of(s);
	lines = s.bone_lines();
	ENGINE_REQUIRE(lines.size() == 1);
	check_near(lines[0].to, {0.5, 1, 0});
	ENGINE_CHECK(s.bone_lines(bar + 1000).empty());
}

ENGINE_TEST(skeletons_and_clips_of_models_nothing_uses_are_freed) {
	const auto folder = fresh_folder("release");
	EditorSession s;
	ENGINE_REQUIRE(s.open_project(folder));
	const auto bar = place(s, animated_bar(s, folder, "bar.glb", slide_and_hold));
	(void)frame_of(s);
	const std::weak_ptr<const animation::ClipSet> clips = s.clip_set(bar);
	const std::weak_ptr<const animation::Rig> rig = s.rig(bar);
	ENGINE_REQUIRE(!clips.expired() && !rig.expired());
	// While the model is in the scene, releasing keeps them: the animator would start again otherwise.
	(void)s.release_unused_assets();
	ENGINE_CHECK(s.clip_set(bar) == clips.lock());
	ENGINE_REQUIRE(s.execute(commands::DeleteEntity{bar}));
	(void)frame_of(s);
	(void)s.release_unused_assets();
	ENGINE_CHECK(clips.expired());
	ENGINE_CHECK(rig.expired());
}

// Milestone 11 slice 3a: the Animator's Graph field, set as one undo step, picks the clips while editing and in Play.
ENGINE_TEST(an_animators_graph_is_an_inspector_field_and_picks_its_clips) {
	const auto* field = animator_properties().find("graph");
	ENGINE_REQUIRE(field != nullptr);
	ENGINE_CHECK(field->type == PropertyType::Asset);
	ENGINE_CHECK_EQ(std::string(field->asset_type), std::string("animgraph"));
	ENGINE_CHECK_EQ(std::string(field->category), std::string("Animation"));
	const auto folder = fresh_folder("graph-field");
	EditorSession s;
	ENGINE_REQUIRE(s.open_project(folder));
	const auto bar = place(s, animated_bar(s, folder, "bar.glb", slide_and_hold));
	const auto graph = graph_asset(s, folder, "bar.animgraph", hold_then_slide);
	(void)frame_of(s);
	ENGINE_CHECK_EQ(std::string(s.animation().status(bar)->clip), std::string("Slide"));
	// Set as the Inspector sets it: through the table, one SetAnimator, one named step.
	const auto steps = s.history_names().size();
	const auto position = s.history_position();
	auto animator = *s.scene().inspect(bar)->components.animator;
	ENGINE_CHECK(property_to_text(field->get(animator)) == "asset 0 ");
	field->set(animator, PropertyValue(graph));
	ENGINE_REQUIRE(s.execute(commands::SetAnimator{bar, animator}));
	ENGINE_CHECK_EQ(s.history_names().size(), steps + 1);
	ENGINE_CHECK(s.scene().inspect(bar)->components.animator->graph == graph);
	(void)frame_of(s);
	auto status = *s.animation().status(bar);
	ENGINE_CHECK(status.graph);
	ENGINE_CHECK_EQ(status.state, std::string("hold"));
	ENGINE_CHECK_EQ(status.clip, std::string("Hold"));
	ENGINE_CHECK(s.asset_problems().empty());
	s.update(250ms);
	ENGINE_CHECK_NEAR(tip_x(frame_of(s), bar), 0, 1e-3);
	// The scene file: the same ANIMATOR line, then the graph's.
	std::ostringstream out;
	ENGINE_REQUIRE(write_scene(out, s.editor_scene().snapshot()));
	const std::string id = std::to_string(bar);
	ENGINE_CHECK(out.str().find("ANIMATOR " + id + " - \"Slide\" 1 1 0 1\nANIMGRAPH " + id + " " + assets::to_string(assets::AssetId{graph.id}) + " \"" +
	                            graph.path + "\"\n") != std::string::npos);
	// In Play the graph runs too, and its parameter moves it on.
	ENGINE_REQUIRE(s.play());
	(void)frame_of(s);
	ENGINE_CHECK_EQ(std::string(s.animation().status(bar)->state), std::string("hold"));
	ENGINE_REQUIRE(s.animation_controls()->set_param(bar, "go", true));
	for (int i = 0; i < 6; ++i) s.update(std::chrono::nanoseconds(5 * EditorSession::fixed_step));
	status = *s.animation().status(bar);
	ENGINE_CHECK_EQ(status.state, std::string("slide"));
	ENGINE_CHECK_NEAR(status.time, 0.5, 1e-6);
	ENGINE_REQUIRE(s.stop());
	// Renaming the graph points the animator at its new path; undo takes the graph away.
	ENGINE_REQUIRE(s.rename_asset(assets::AssetId{graph.id}, "anim/moved.animgraph"));
	const auto moved = s.scene().inspect(bar)->components.animator->graph;
	ENGINE_CHECK_EQ(moved.path, std::string("anim/moved.animgraph"));
	ENGINE_CHECK_EQ(moved.id, graph.id);
	while (s.history_position() > position) ENGINE_REQUIRE(s.undo());
	ENGINE_CHECK(s.scene().inspect(bar)->components.animator->graph.empty());
	(void)frame_of(s);
	ENGINE_CHECK(!s.animation().status(bar)->graph);
	ENGINE_CHECK_EQ(std::string(s.animation().status(bar)->clip), std::string("Slide"));
}

// A graph's problems stay among the viewport's problems for as long as the animator keeps that graph, though the
// animation system says each only once, when it binds; a graph that cannot be read leaves the clip playing.
ENGINE_TEST(graph_problems_are_shown_for_as_long_as_the_graph_is_bound) {
	const auto folder = fresh_folder("graph-problems");
	EditorSession s;
	ENGINE_REQUIRE(s.open_project(folder));
	const auto bar = place(s, animated_bar(s, folder, "bar.glb", slide_and_hold));
	const auto name = s.scene().inspect(bar)->name;
	const auto lacking = graph_asset(s, folder, "lacking.animgraph",
	                                 "ENGINE_ANIMGRAPH 1\nstate hold clip \"Hold\"\nstate gone clip \"Missing\"\ntransition hold gone exit 0.5\n");
	const auto good = graph_asset(s, folder, "good.animgraph", hold_then_slide);
	const auto with_graph = [&](const AssetRef& graph) {
		auto animator = *s.scene().inspect(bar)->components.animator;
		animator.graph = graph;
		ENGINE_REQUIRE(s.execute(commands::SetAnimator{bar, animator}));
	};
	with_graph(lacking);
	const std::string said = "Animator on '" + name + "': state 'gone': clip 'Missing' is not in the model";
	for (int i = 0; i < 4; ++i) {
		(void)frame_of(s);
		s.update(100ms);
		ENGINE_CHECK(any_problem(s, said));
		ENGINE_CHECK_EQ(s.asset_problems().size(), std::size_t{1});
	}
	ENGINE_CHECK(s.animation().status(bar)->graph);
	// In Play: the run's own animators bind again and say it again; Stop goes back to the preview's, still bound.
	ENGINE_REQUIRE(s.play());
	for (int i = 0; i < 3; ++i) {
		(void)frame_of(s);
		ENGINE_CHECK(any_problem(s, said));
		s.update(std::chrono::nanoseconds(EditorSession::fixed_step));
	}
	ENGINE_REQUIRE(s.stop());
	(void)frame_of(s);
	ENGINE_CHECK(any_problem(s, said));
	// The run's animator going away ends the run's bind, not the preview's: after Stop the problem is still listed.
	ENGINE_REQUIRE(s.play());
	(void)frame_of(s);
	ENGINE_CHECK(any_problem(s, said));
	ENGINE_REQUIRE(s.execute(commands::DeleteEntity{bar}));
	(void)frame_of(s);
	ENGINE_CHECK(!any_problem(s, said));
	ENGINE_REQUIRE(s.stop());
	for (int i = 0; i < 2; ++i) {
		(void)frame_of(s);
		ENGINE_CHECK(any_problem(s, said));
	}
	// Another graph ends that bind, and its problem with it.
	with_graph(good);
	(void)frame_of(s);
	(void)frame_of(s);
	ENGINE_CHECK(s.asset_problems().empty());
	ENGINE_CHECK_EQ(std::string(s.animation().status(bar)->state), std::string("hold"));
	// A graph that is not there, or is not a graph: said every frame, and the clip plays as if there were none.
	with_graph(AssetRef{0x0123456789abcdefull, "anim/none.animgraph"});
	for (int i = 0; i < 2; ++i) {
		(void)frame_of(s);
		ENGINE_CHECK(any_problem(s, "Animator on '" + name + "': Animation graph 'anim/none.animgraph' cannot be used: it is not in the asset folder"));
	}
	ENGINE_CHECK(!s.animation().status(bar)->graph);
	ENGINE_CHECK_EQ(std::string(s.animation().status(bar)->clip), std::string("Slide"));
	with_graph(s.scene().inspect(bar)->components.mesh->mesh_asset);
	(void)frame_of(s);
	ENGINE_CHECK(any_problem(s, "is not an animation graph"));
	ENGINE_CHECK(!s.animation().status(bar)->graph);
	// A graph that does not read is not read again every frame: mended on disk, it is used once it is re-imported.
	const auto broken = graph_asset(s, folder, "broken.animgraph", hold_then_slide);
	const auto file = s.asset_folder() / broken.path;
	std::ofstream(file, std::ios::binary | std::ios::trunc) << "ENGINE_ANIMGRAPH 1\nstate walk clip\n";
	ENGINE_REQUIRE(s.reload_asset(assets::AssetId{broken.id}));
	with_graph(broken);
	const std::string unread = "Animator on '" + name + "': Animation graph '" + broken.path + "' cannot be used";
	for (int i = 0; i < 2; ++i) {
		(void)frame_of(s);
		ENGINE_CHECK(any_problem(s, unread));
		ENGINE_CHECK(!s.animation().status(bar)->graph);
	}
	std::ofstream(file, std::ios::binary | std::ios::trunc) << hold_then_slide;
	(void)frame_of(s);
	ENGINE_CHECK(any_problem(s, unread));
	ENGINE_REQUIRE(s.reload_asset(assets::AssetId{broken.id}));
	(void)frame_of(s);
	ENGINE_CHECK(s.asset_problems().empty());
	ENGINE_CHECK(s.animation().status(bar)->graph);
}

// Milestone 11 slice 4: a graph is text the Script Editor opens. It is checked as it would be read (the error with its
// line; with a model, the clips the model lacks), saved only when it reads, and the animators using it run the new text
// from the next frame, in the preview and in Play. A new graph is made from its text; an Animator is given one as one
// undo step; the Animation panel's Graph block reads the state, fade, parameters and transitions.
ENGINE_TEST(a_graph_is_edited_as_text_and_its_animators_run_the_saved_text_at_once) {
	const auto folder = fresh_folder("graph-text");
	EditorSession s;
	ENGINE_REQUIRE(s.open_project(folder));
	const auto model = animated_bar(s, folder, "bar.glb", slide_and_hold);
	const auto bar = place(s, model);
	const auto graph = graph_asset(s, folder, "bar.animgraph", hold_then_slide);
	const assets::AssetId graph_id{graph.id};

	// Opened as text, as a script is.
	const auto file = s.script_file(graph_id);
	ENGINE_CHECK(!file.empty() && file.extension() == ".animgraph");
	const auto text = s.script_text(graph_id);
	ENGINE_REQUIRE(text);
	ENGINE_CHECK_EQ(text.value(), hold_then_slide);
	ENGINE_CHECK(!s.check_script(graph_id, hold_then_slide)); // Not Lua.

	// Checked: the graph, its clips, and with the model those it lacks; the error names its line.
	const auto checked = s.check_graph(hold_then_slide, model);
	ENGINE_REQUIRE(checked);
	ENGINE_CHECK_EQ(checked.value().graph.states.size(), std::size_t{2});
	ENGINE_CHECK((checked.value().clips == std::vector<std::string>{"Hold", "Slide"}));
	ENGINE_CHECK(!checked.value().model.empty() && checked.value().missing.empty());
	const std::string lacking = "ENGINE_ANIMGRAPH 1\nparam go bool 0\nparam level float 0\nstart hold\nstate hold clip \"Hold\"\nstate slide clip \"Slide\"\n"
	                            "state fly blend1d level\npoint fly 0 \"Fly\"\npoint fly 1 \"Slide\"\ntransition hold slide when go\ntransition any fly when go == 0\n";
	const auto missing = s.check_graph(lacking, model);
	ENGINE_REQUIRE(missing);
	ENGINE_CHECK((missing.value().missing == std::vector<std::string>{"state 'fly' plays 'Fly'"}));
	ENGINE_CHECK(s.check_graph(lacking).value().missing.empty()); // Without a model nothing is looked up.
	// Two states playing the same missing clip are both named; the clip is listed once.
	const auto shared = s.check_graph(lacking + "state glide clip \"Fly\"\ntransition fly glide exit 1\n", model);
	ENGINE_REQUIRE(shared);
	ENGINE_CHECK((shared.value().missing == std::vector<std::string>{"state 'fly' plays 'Fly'", "state 'glide' plays 'Fly'"}));
	ENGINE_CHECK_EQ(std::ranges::count(shared.value().clips, std::string("Fly")), std::ptrdiff_t{1});
	ENGINE_CHECK(!s.check_graph(lacking, graph_id));          // A graph is not a model.
	const auto broken = s.check_graph("ENGINE_ANIMGRAPH 1\nstate a clip \"Hold\"\n\ntransition a b exit 1\n");
	ENGINE_REQUIRE(!broken);
	ENGINE_CHECK(broken.error().message.find("line 4") != std::string::npos);

	// Saved only when it reads: the file keeps what it held.
	ENGINE_CHECK(!s.save_script(graph_id, "ENGINE_ANIMGRAPH 1\nstate a clip \"Hold\"\n\ntransition a b exit 1\n"));
	ENGINE_CHECK_EQ(read_file(file), hold_then_slide);
	(void)frame_of(s);
	ENGINE_CHECK_EQ(std::string(s.animation().status(bar)->clip), std::string("Slide")); // No graph yet: the clip plays.

	// Given to the bar's Animator: one undo step; refused on an entity without an Animator and for what is not a graph.
	const auto steps = s.history_names().size();
	ENGINE_REQUIRE(s.assign_graph(bar, graph_id));
	ENGINE_CHECK_EQ(s.history_names().size(), steps + 1);
	const auto names = s.history_names();
	const std::string latest = names[s.history_position() - 1];
	ENGINE_CHECK_EQ(latest, std::string("Assign Graph"));
	ENGINE_CHECK(s.scene().inspect(bar)->components.animator->graph == graph);
	ENGINE_CHECK(!s.assign_graph(bar, model));
	const auto plain = s.execute(commands::CreateEntity{"Plain", Transform{}, 0, 0, Components{}});
	ENGINE_REQUIRE(plain);
	ENGINE_CHECK(!s.assign_graph(plain.value().created.front(), graph_id));
	(void)frame_of(s);
	ENGINE_CHECK_EQ(std::string(s.animation().status(bar)->state), std::string("hold"));

	// The Graph block's view of it.
	auto view = s.graph_overview(bar);
	ENGINE_REQUIRE(view.has_value());
	ENGINE_CHECK_EQ(view->state, std::string("hold"));
	ENGINE_REQUIRE(view->stack.size() == 1);
	ENGINE_CHECK_NEAR(view->stack[0].weight, 1.0, 1e-12);
	ENGINE_REQUIRE(view->params.size() == 1);
	ENGINE_CHECK_EQ(view->params[0].name, std::string("go"));
	ENGINE_REQUIRE(view->transitions.size() == 1);
	ENGINE_CHECK_EQ(view->transitions[0].text, std::string("transition hold slide when go"));
	ENGINE_CHECK(view->transitions[0].from_here && !view->transitions[0].holds);
	ENGINE_REQUIRE(s.animation_controls()->set_param(bar, "go", true));
	ENGINE_CHECK(s.graph_overview(bar)->transitions[0].holds);
	ENGINE_REQUIRE(s.animation_controls()->set_param(bar, "go", false));
	ENGINE_CHECK(!s.graph_overview(EntityId(9999)).has_value());

	// Saved with a comment and a slower crossfade: kept as typed, and the preview runs it from the next frame.
	const std::string faded = "ENGINE_ANIMGRAPH 1\n# Typed in the editor.\nparam go bool 1\nblend 0.5\nstart hold\nstate hold clip \"Hold\" loop 1\n"
	                          "state slide clip \"Slide\" loop 1\ntransition hold slide when go\n";
	ENGINE_REQUIRE(s.save_script(graph_id, faded));
	ENGINE_CHECK_EQ(read_file(file), faded);
	(void)frame_of(s);
	s.update(100ms);
	(void)frame_of(s);
	view = s.graph_overview(bar);
	ENGINE_REQUIRE(view.has_value());
	ENGINE_CHECK_EQ(view->state, std::string("slide")); // `go` starts true now.
	ENGINE_REQUIRE(view->stack.size() == 2);             // Hold fading out over half a second.
	ENGINE_CHECK_EQ(view->stack[0].state, std::string("hold"));
	ENGINE_CHECK_NEAR(view->stack[0].weight + view->stack[1].weight, 1.0, 1e-9);
	ENGINE_CHECK(view->stack[1].weight > 0 && view->stack[1].weight < 1);
	ENGINE_CHECK(!view->transitions[0].from_here);
	ENGINE_CHECK(s.asset_problems().empty());

	// Clips `play` started, one fading in over the other: each is its own entry, by its clip, not one "played" sum.
	ENGINE_REQUIRE(s.animation_controls()->play(bar, "Hold", 0.5));
	s.update(100ms);
	(void)frame_of(s);
	ENGINE_REQUIRE(s.animation_controls()->play(bar, "Slide", 0.5));
	s.update(100ms);
	(void)frame_of(s);
	view = s.graph_overview(bar);
	ENGINE_REQUIRE(view.has_value());
	ENGINE_CHECK(view->state.empty());
	std::vector<std::string> played;
	double total = 0;
	for (const auto &fading : view->stack) {
		total += fading.weight;
		if (fading.state.empty()) played.push_back(fading.clip);
		else ENGINE_CHECK(fading.clip.empty());
	}
	ENGINE_CHECK_NEAR(total, 1.0, 1e-9);
	ENGINE_CHECK((played == std::vector<std::string>{"Hold", "Slide"}));
	ENGINE_REQUIRE(s.save_script(graph_id, faded)); // Back to the graph's own states.
	(void)frame_of(s);

	// In Play too: the run's animator takes a saved change on its next frame.
	ENGINE_REQUIRE(s.play());
	(void)frame_of(s);
	for (int i = 0; i < 3; ++i) s.update(std::chrono::nanoseconds(5 * EditorSession::fixed_step));
	ENGINE_CHECK_EQ(std::string(s.animation().status(bar)->state), std::string("slide"));
	ENGINE_REQUIRE(s.save_script(graph_id, hold_then_slide)); // `go` starts false again.
	(void)frame_of(s);
	s.update(std::chrono::nanoseconds(EditorSession::fixed_step));
	ENGINE_CHECK_EQ(std::string(s.animation().status(bar)->state), std::string("hold"));
	ENGINE_REQUIRE(s.stop());

	// A new graph from its text: checked first, written as typed, catalogued as a graph.
	ENGINE_CHECK(!s.create_graph("Animation/Bad.animgraph", "ENGINE_ANIMGRAPH 1\n"));
	ENGINE_CHECK(!std::filesystem::exists(folder / "Assets" / "Animation" / "Bad.animgraph"));
	const auto made = s.create_graph("Animation/New.animgraph", faded);
	ENGINE_REQUIRE(made);
	ENGINE_CHECK_EQ(read_file(folder / "Assets" / "Animation" / "New.animgraph"), faded);
	ENGINE_CHECK(ref_of(s, made.value()).path == "Animation/New.animgraph");
	const auto made_text = s.script_text(made.value());
	ENGINE_REQUIRE(made_text);
	ENGINE_CHECK_EQ(made_text.value(), faded);
}
