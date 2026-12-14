#include <engine/runtime/horde_parts.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <numbers>

namespace engine::runtime {

namespace {

std::string lower(std::string text)
{
	for (char &c : text) c = char(std::tolower(static_cast<unsigned char>(c)));
	return text;
}

} // namespace

std::array<std::optional<std::size_t>, std::size_t(horde::Clip::Count)> HordeDrawing::match_clips(const animation::ClipSet &clips)
{
	// Zombie-like first: a bite or a punch before a sword's attack.
	static const std::array<std::vector<const char *>, std::size_t(horde::Clip::Count)> words{{
		{"idle"},
		{"walk"},
		{"run", "jog", "sprint"},
		{"bite", "punch", "attack", "swing", "slash"},
		{"hit", "react", "stagger", "flinch"},
		{"death", "die", "dead"},
	}};
	std::array<std::optional<std::size_t>, std::size_t(horde::Clip::Count)> found;
	for (std::size_t kind = 0; kind < words.size(); ++kind) {
		for (const char *word : words[kind]) {
			// A name that starts with the word ("Idle_Loop") beats one that only has it ("Crouch_Idle_Loop"); then the
			// shortest ("Walk_Loop" over "Walk_Formal_Loop").
			std::optional<std::size_t> best;
			bool best_starts = false;
			for (std::size_t c = 0; c < clips.size(); ++c) {
				const std::string name = lower(clips.name(c));
				const auto at = name.find(word);
				if (at == std::string::npos) continue;
				const bool starts = at == 0;
				if (!best || (starts && !best_starts) || (starts == best_starts && name.size() < clips.name(*best).size())) {
					best = c;
					best_starts = starts;
				}
			}
			if (best) {
				found[kind] = best;
				break;
			}
		}
	}
	// What is missing borrows: run from walk, walk from idle, idle from the first clip.
	const auto idle = std::size_t(horde::Clip::Idle), walk = std::size_t(horde::Clip::Walk), run = std::size_t(horde::Clip::Run);
	if (!found[idle] && clips.size()) found[idle] = 0;
	if (!found[walk]) found[walk] = found[idle];
	if (!found[run]) found[run] = found[walk];
	for (const auto kind : {horde::Clip::Attack, horde::Clip::Hit}) {
		if (!found[std::size_t(kind)]) found[std::size_t(kind)] = found[idle];
	}
	return found;
}

void HordeDrawing::begin_tick(const horde::HordeWorld *world)
{
	before_.clear();
	if (!world) return;
	before_.reserve(world->size());
	for (std::size_t i = 0; i < world->size(); ++i)
		before_.push_back({world->ids()[i], world->positions()[i], world->yaws()[i], world->clips()[i], world->clip_times()[i]});
	std::sort(before_.begin(), before_.end(), [](const HordeAgentState &a, const HordeAgentState &b) { return a.id < b.id; });
}

HordeAgentState HordeDrawing::between(const HordeAgentState *before, const HordeAgentState &after, double alpha)
{
	if (!before || !(alpha < 1) || before->clip != after.clip || after.clip_time < before->clip_time) return after;
	const double dx = double(after.position.x) - double(before->position.x), dz = double(after.position.z) - double(before->position.z);
	if (dx * dx + dz * dz > teleport_distance * teleport_distance) return after;
	if (!(alpha > 0)) return *before;
	HordeAgentState out = after;
	out.position.x = float(double(before->position.x) + dx * alpha);
	out.position.z = float(double(before->position.z) + dz * alpha);
	const double turn = std::remainder(double(after.yaw) - double(before->yaw), 2 * std::numbers::pi);
	out.yaw = float(double(before->yaw) + turn * alpha);
	out.clip_time = float(double(before->clip_time) + (double(after.clip_time) - double(before->clip_time)) * alpha);
	return out;
}

void HordeDrawing::add(SceneParts &parts, const SceneView &view, const gameplay::Game &game, const std::function<void(const std::string &)> &problem,
					   double alpha)
{
	stats_ = {};
	const horde::HordeWorld *h = game.horde();
	if (!h) return;
	// Each agent as drawn: between its two tick states, found by id, or as the tick left it.
	std::vector<HordeAgentState> agents(h->size());
	for (std::size_t i = 0; i < h->size(); ++i) {
		const HordeAgentState after{h->ids()[i], h->positions()[i], h->yaws()[i], h->clips()[i], h->clip_times()[i]};
		const HordeAgentState *before = nullptr;
		if (alpha < 1 && !before_.empty()) {
			const auto found = std::lower_bound(before_.begin(), before_.end(), after.id, [](const HordeAgentState &a, std::uint32_t id) { return a.id < id; });
			if (found != before_.end() && found->id == after.id) before = &*found;
		}
		agents[i] = before ? between(before, after, alpha) : after;
	}
	const auto &spawners = game.horde_spawners();
	// The templates: each spawner's own binding, hidden; agents start from copies of them.
	std::vector<std::optional<renderer::MeshBinding>> templates(spawners.size());
	for (std::size_t s = 0; s < spawners.size(); ++s) {
		for (auto &binding : parts.meshes) {
			if (binding.entity == spawners[s]) {
				templates[s] = binding;
				binding.visible = false;
				break;
			}
		}
		Look &look = looks_[spawners[s]];
		if (!look.resolved) {
			look.resolved = true;
			std::string why;
			look.clips = view.clip_set(spawners[s], &why);
			if (look.clips) {
				const auto matched = match_clips(*look.clips);
				for (std::size_t k = 0; k < matched.size(); ++k) {
					if (matched[k]) look.names[k] = look.clips->name(*matched[k]);
				}
			}
		}
		if (!templates[s]) problem("Horde spawner " + std::to_string(spawners[s]) + " has no model: its agents are not drawn");
		// Its clips baked for its far agents, once, when Play starts rather than when the first one is far.
		if (templates[s] && options.crowds && !look.bake_tried) {
			look.bake_tried = true;
			const auto mesh = view.content().resources().find(templates[s]->mesh);
			if (mesh && look.clips) {
				for (const auto &[other, seen] : looks_) {
					if (other != spawners[s] && seen.baked && seen.baked_mesh == mesh.get() && seen.clips == look.clips && seen.names == look.names) {
						look.baked = seen.baked;
						look.baked_mesh = mesh.get();
						break;
					}
				}
				if (!look.baked) {
					std::vector<ClipToBake> wanted;
					for (std::size_t k = 0; k < look.names.size(); ++k) {
						const auto kind = horde::Clip(k);
						wanted.push_back({look.names[k], kind == horde::Clip::Idle || kind == horde::Clip::Walk || kind == horde::Clip::Run});
					}
					const std::uint64_t id = std::uint64_t(reinterpret_cast<std::uintptr_t>(mesh.get())) ^ (std::uint64_t(spawners[s]) << 40);
					if (auto baked = bake_vertex_animation(*mesh, look.clips, wanted, id)) {
						look.baked = std::move(baked.value());
						look.baked_mesh = mesh.get();
					} else {
						problem("Horde spawner " + std::to_string(spawners[s]) + ": its clips cannot be baked (" + baked.error().message + "); its agents are all skinned");
					}
				}
			}
		}
	}
	// Which agents are skinned: the nearest to the player's view, up to the budget.
	const auto &ids = h->ids();
	std::vector<bool> skinned(h->size(), true);
	if (options.crowds && h->size() > options.skinned_budget) {
		const EntityId eye_entity = game.camera() ? game.camera() : game.player();
		const auto eye = eye_entity ? view.scene().world_transform(eye_entity) : std::nullopt;
		const float ex = eye ? float(eye->matrix[12]) : 0.0f, ez = eye ? float(eye->matrix[14]) : 0.0f;
		std::vector<std::pair<float, std::size_t>> by_distance;
		by_distance.reserve(h->size());
		for (std::size_t i = 0; i < h->size(); ++i) {
			const auto d = agents[i].position - horde::Vec2{ex, ez};
			by_distance.push_back({d.x * d.x + d.z * d.z, i});
		}
		std::nth_element(by_distance.begin(), by_distance.begin() + std::ptrdiff_t(options.skinned_budget), by_distance.end());
		std::fill(skinned.begin(), skinned.end(), false);
		for (std::size_t k = 0; k < options.skinned_budget; ++k) skinned[by_distance[k].second] = true;
	}
	// The far ones' spawners need their clips baked; a spawner whose bake fails draws all its agents skinned.
	std::vector<std::shared_ptr<renderer::Crowd>> crowds(spawners.size());
	for (std::size_t i = 0; i < h->size(); ++i) {
		const std::size_t s = h->looks()[i];
		if (skinned[i] || s >= spawners.size() || !templates[s]) continue;
		const Look &look = looks_[spawners[s]];
		if (!look.baked) {
			skinned[i] = true;
			continue;
		}
		if (!crowds[s]) {
			crowds[s] = std::make_shared<renderer::Crowd>();
			crowds[s]->animation = look.baked->animation;
		}
	}
	// Each skinned agent's animator: its spawner's clips, its clip, looping but for attacks, hits and deaths.
	std::vector<animation::AnimatorInput> animators;
	animators.reserve(h->size());
	for (std::size_t i = 0; i < h->size(); ++i) {
		const std::size_t s = h->looks()[i];
		if (!skinned[i] || s >= spawners.size() || !templates[s]) continue;
		const Look &look = looks_[spawners[s]];
		if (!look.clips) continue;
		const auto clip = agents[i].clip;
		animation::AnimatorInput in;
		in.entity = renderer::runtime_object_base + 0x100000000ull + ids[i];
		in.clips = look.clips;
		in.clip = look.names[std::size_t(clip)];
		in.loop = clip == horde::Clip::Idle || clip == horde::Clip::Walk || clip == horde::Clip::Run;
		animators.push_back(std::move(in));
	}
	animation_.set_animators(animators);
	for (std::size_t i = 0; i < h->size(); ++i) {
		const std::size_t s = h->looks()[i];
		if (s >= spawners.size() || !templates[s]) continue;
		if (!skinned[i]) {
			// Far: an instance of its spawner's crowd, between two baked frames of its clip.
			const auto p = agents[i].position;
			const double yaw = double(agents[i].yaw) + std::numbers::pi, scale = double(h->scales()[i]);
			const float c = float(std::cos(yaw) * scale), sn = float(std::sin(yaw) * scale);
			renderer::CrowdInstance instance;
			instance.world = {c, 0, -sn, 0, 0, float(scale), 0, 0, sn, 0, c, 0, p.x, 0, p.z, 1};
			const auto clip = agents[i].clip;
			looks_[spawners[s]].baked->clips[std::size_t(clip)].frames_at(double(agents[i].clip_time), instance.frame_a, instance.frame_b, instance.blend);
			instance.tint = 0.82f + 0.06f * float(h->variations()[i] % 4);
			crowds[s]->instances.push_back(instance);
			++stats_.drawn;
			++stats_.crowd;
			++stats_.posed;
			continue;
		}
		const std::uint64_t key = renderer::runtime_object_base + 0x100000000ull + ids[i];
		renderer::MeshBinding b = *templates[s];
		b.entity = key;
		b.visible = true;
		b.outline = renderer::Outline::None;
		// Placed at the agent, turned by its yaw (0 faces -z; the models face +z, so half a turn more), at its scale.
		const auto p = agents[i].position;
		const double yaw = double(agents[i].yaw) + std::numbers::pi;
		const double scale = double(h->scales()[i]);
		const double c = std::cos(yaw) * scale, sn = std::sin(yaw) * scale;
		WorldTransform world;
		world.matrix = {c, 0, -sn, 0, 0, scale, 0, 0, sn, 0, c, 0, double(p.x), 0, double(p.z), 1};
		b.world = world;
		b.pose = nullptr;
		if (looks_[spawners[s]].clips) {
			const auto clip = agents[i].clip;
			const double duration = [&] {
				const auto &look = looks_[spawners[s]];
				const auto found = look.clips->find(look.names[std::size_t(clip)]);
				return found ? look.clips->duration(*found) : 0.0;
			}();
			double t = double(agents[i].clip_time);
			// Deaths, hits and attacks play once and hold their last pose.
			if (clip != horde::Clip::Idle && clip != horde::Clip::Walk && clip != horde::Clip::Run && duration > 0) t = std::min(t, duration - 1e-3);
			(void)animation_.set_time(key, t);
			b.pose = animation_.pose(key);
			++stats_.posed;
		}
		parts.meshes.push_back(std::move(b));
		++stats_.drawn;
		++stats_.skinned;
	}
	// The crowds, one binding each, keyed by spawner.
	for (std::size_t s = 0; s < spawners.size(); ++s) {
		if (looks_[spawners[s]].baked) ++stats_.baked;
		if (!crowds[s] || crowds[s]->instances.empty()) continue;
		renderer::MeshBinding b = *templates[s];
		b.entity = renderer::runtime_object_base + 0x200000000ull + spawners[s];
		b.visible = true;
		b.outline = renderer::Outline::None;
		b.pose = nullptr;
		WorldTransform identity;
		identity.matrix = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
		b.world = identity;
		b.crowd = std::move(crowds[s]);
		parts.meshes.push_back(std::move(b));
	}
}

} // namespace engine::runtime
