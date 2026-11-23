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

void HordeDrawing::add(SceneParts &parts, const SceneView &view, const gameplay::Game &game, const std::function<void(const std::string &)> &problem)
{
	stats_ = {};
	const horde::HordeWorld *h = game.horde();
	if (!h) return;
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
	}
	// Each agent's animator: its spawner's clips, its clip, looping but for attacks, hits and deaths.
	std::vector<animation::AnimatorInput> animators;
	animators.reserve(h->size());
	const auto &ids = h->ids();
	for (std::size_t i = 0; i < h->size(); ++i) {
		const std::size_t s = h->looks()[i];
		if (s >= spawners.size() || !templates[s]) continue;
		const Look &look = looks_[spawners[s]];
		if (!look.clips) continue;
		const auto clip = h->clips()[i];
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
		const std::uint64_t key = renderer::runtime_object_base + 0x100000000ull + ids[i];
		renderer::MeshBinding b = *templates[s];
		b.entity = key;
		b.visible = true;
		b.outline = renderer::Outline::None;
		// Placed at the agent, turned by its yaw (0 faces -z; the models face +z, so half a turn more), at its scale.
		const auto p = h->positions()[i];
		const double yaw = double(h->yaws()[i]) + std::numbers::pi;
		const double scale = double(h->scales()[i]);
		const double c = std::cos(yaw) * scale, sn = std::sin(yaw) * scale;
		WorldTransform world;
		world.matrix = {c, 0, -sn, 0, 0, scale, 0, 0, sn, 0, c, 0, double(p.x), 0, double(p.z), 1};
		b.world = world;
		b.pose = nullptr;
		if (looks_[spawners[s]].clips) {
			const auto clip = h->clips()[i];
			const double duration = [&] {
				const auto &look = looks_[spawners[s]];
				const auto found = look.clips->find(look.names[std::size_t(clip)]);
				return found ? look.clips->duration(*found) : 0.0;
			}();
			double t = double(h->clip_times()[i]);
			// Deaths, hits and attacks play once and hold their last pose.
			if (clip != horde::Clip::Idle && clip != horde::Clip::Walk && clip != horde::Clip::Run && duration > 0) t = std::min(t, duration - 1e-3);
			(void)animation_.set_time(key, t);
			b.pose = animation_.pose(key);
			++stats_.posed;
		}
		parts.meshes.push_back(std::move(b));
		++stats_.drawn;
	}
}

} // namespace engine::runtime
