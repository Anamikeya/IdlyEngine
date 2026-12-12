#include "arena_view.h"

#include "arena_from_scene.h"

#include <engine/runtime/frame_parts.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace dead_signal {

using namespace engine;

namespace {

constexpr float chest = 1.15f; // Where shots fly, above the ground.

// A character standing at (x, z) turned by yaw (0 faces -z). The mannequin faces +z, so it turns half a circle more.
WorldTransform placed(float x, float z, float yaw)
{
	const double a = static_cast<double>(yaw) + std::numbers::pi;
	const double c = std::cos(a), s = std::sin(a);
	WorldTransform t;
	t.matrix = {c, 0, -s, 0, 0, 1, 0, 0, s, 0, c, 0, static_cast<double>(x), 0, static_cast<double>(z), 1};
	return t;
}

std::array<double, 4> mul(const std::array<double, 16> &m, std::array<double, 4> v)
{
	std::array<double, 4> r{};
	for (int row = 0; row < 4; ++row) {
		for (int col = 0; col < 4; ++col) {
			r[static_cast<std::size_t>(row)] += m[static_cast<std::size_t>(col * 4 + row)] * v[static_cast<std::size_t>(col)];
		}
	}
	return r;
}

} // namespace

std::array<float, 3> ArenaView::player_color(std::uint8_t slot)
{
	static constexpr std::array<std::array<float, 3>, 4> colors{{{0.30f, 0.62f, 1.00f}, {1.00f, 0.58f, 0.20f}, {0.40f, 0.92f, 0.45f}, {0.86f, 0.45f, 1.00f}}};
	return colors[slot % 4];
}

ArenaView::~ArenaView() = default;

Result<std::unique_ptr<ArenaView>> ArenaView::open(player::GameFiles files, bool mobile)
{
	std::unique_ptr<ArenaView> v(new ArenaView());
	v->files_ = std::move(files);
	v->mobile_ = mobile;
	if (v->files_.assets) {
		if (auto opened = v->content_.open(v->files_.assets); !opened) {
			return fail(opened.error().code, "The game's assets cannot be opened: " + opened.error().message);
		}
	}
	auto scene = player::read_game_scene(*v->files_.root, v->files_.settings.start_scene);
	if (!scene) {
		return scene.error();
	}
	v->arena_ = arena_from_scene(scene.value(), &v->problems_);
	for (const auto &e : scene.value().entities) {
		for (std::size_t i = 0; i < 4; ++i) {
			if (e.name == "Survivor Look " + std::to_string(i + 1)) {
				v->survivor_looks_[i] = e.id;
			}
		}
		if (e.name == "Zombie Look") {
			v->zombie_look_ = e.id;
		} else if (e.name == "Zombie Runner Look") {
			v->runner_look_ = e.id;
		} else if (e.name == "Hurt Look") {
			v->hurt_look_ = e.id;
		}
	}
	if (!v->survivor_looks_[0] || !v->zombie_look_) {
		return fail(ErrorCode::NotFound, "The arena scene needs entities named 'Survivor Look 1' and 'Zombie Look' to draw the characters with");
	}
	// Missing looks fall back to those there are.
	for (auto &look : v->survivor_looks_) {
		look = look ? look : v->survivor_looks_[0];
	}
	v->runner_look_ = v->runner_look_ ? v->runner_look_ : v->zombie_look_;
	auto started = runtime::PlaySession::start(scene.value(), v->content_);
	if (!started) {
		return fail(started.error().code, "The arena cannot start: " + started.error().message);
	}
	v->run_ = std::move(started.value());
	v->run_->pause(); // The scene stands still; only the characters move, from the snapshots.
	v->entities_ = v->run_->scene().snapshot().entities;
	const auto view = v->run_->view();
	std::string problem;
	v->survivor_clips_ = view.clip_set(v->survivor_looks_[0], &problem);
	if (!v->survivor_clips_) {
		v->problems_.push_back("Survivor Look: " + problem);
	}
	v->zombie_clips_ = view.clip_set(v->zombie_look_, &problem);
	if (!v->zombie_clips_) {
		v->problems_.push_back("Zombie Look: " + problem);
	}
	return v;
}

std::vector<std::string> ArenaView::take_problems()
{
	return std::exchange(problems_, {});
}

void ArenaView::add_effects(const WorldView &view)
{
	const auto random = [this] {
		effect_seed_ = effect_seed_ * 1664525u + 1013904223u;
		return static_cast<float>(effect_seed_ >> 8) / static_cast<float>(1u << 24);
	};
	for (const auto &shot : view.new_shots) {
		const Vec2 d = shot.to - shot.from;
		const float l = length(d);
		if (l < 0.05f) {
			continue;
		}
		constexpr float speed = 140;
		const auto color = player_color(shot.slot);
		Particle tracer;
		tracer.position = {shot.from.x, chest, shot.from.z};
		tracer.velocity = {d.x / l * speed, 0, d.z / l * speed};
		tracer.life = tracer.max_life = l / speed;
		tracer.size = 0.07f;
		tracer.color = {1.0f, 0.85f + color[1] * 0.1f, 0.55f, 1.0f};
		tracer.batch = 0;
		particles_.push_back(tracer);
		Particle flash;
		flash.position = tracer.position;
		flash.life = flash.max_life = 0.06f;
		flash.size = 0.6f;
		flash.color = {1.0f, 0.75f, 0.35f, 1.0f};
		flash.batch = 1;
		particles_.push_back(flash);
		if (shot.hit_zombie) {
			for (int i = 0; i < 7; ++i) {
				Particle blood;
				blood.position = {shot.to.x, chest + (random() - 0.5f) * 0.3f, shot.to.z};
				blood.velocity = {d.x / l * 1.5f + (random() - 0.5f) * 3, random() * 2.5f, d.z / l * 1.5f + (random() - 0.5f) * 3};
				blood.life = blood.max_life = 0.35f + random() * 0.25f;
				blood.size = 0.09f + random() * 0.08f;
				blood.color = {0.35f, 0.02f, 0.02f, 0.9f};
				blood.batch = 2;
				particles_.push_back(blood);
			}
		}
	}
	// A burst gone mad (a host far ahead) never piles up.
	if (particles_.size() > 2000) {
		particles_.erase(particles_.begin(), particles_.begin() + static_cast<std::ptrdiff_t>(particles_.size() - 2000));
	}
}

std::vector<renderer::RenderParticles> ArenaView::particles(double seconds)
{
	const float dt = static_cast<float>(std::clamp(seconds, 0.0, 0.1));
	std::vector<renderer::RenderParticles> batches(3);
	batches[0].key = 1;
	batches[0].blend = renderer::ParticleBlendMode::Additive;
	batches[0].strength = 3;
	batches[0].stretch = 0.035; // A streak 5 m long at 140 m/s.
	batches[1].key = 2;
	batches[1].blend = renderer::ParticleBlendMode::Additive;
	batches[1].strength = 4;
	batches[2].key = 3;
	batches[2].blend = renderer::ParticleBlendMode::Alpha;
	for (auto &p : particles_) {
		p.life -= dt;
		for (int i = 0; i < 3; ++i) {
			p.position[static_cast<std::size_t>(i)] += p.velocity[static_cast<std::size_t>(i)] * dt;
		}
		if (p.batch == 2) {
			p.velocity[1] -= 9.8f * dt;
		}
		if (p.life > 0) {
			auto color = p.color;
			color[3] *= std::clamp(p.life / p.max_life * 1.5f, 0.0f, 1.0f);
			batches[static_cast<std::size_t>(p.batch)].particles.push_back({p.position, p.velocity, p.size, 0, color});
		}
	}
	std::erase_if(particles_, [](const Particle &p) { return p.life <= 0; });
	std::erase_if(batches, [](const renderer::RenderParticles &b) { return b.particles.empty(); });
	return batches;
}

Result<renderer::Frame> ArenaView::frame(const WorldView &view, double aspect, double seconds)
{
	add_effects(view);
	const auto problem = [this](const std::string &text) {
		if (std::find(problems_.begin(), problems_.end(), text) == problems_.end() && problems_.size() < 50) {
			problems_.push_back(text);
		}
	};
	const auto scene_view = run_->view();
	runtime::ScenePartsOptions options;
	options.shown = [this](EntityId id) {
		return std::find(survivor_looks_.begin(), survivor_looks_.end(), id) == survivor_looks_.end() && id != zombie_look_ && id != runner_look_ &&
			   id != hurt_look_;
	};
	options.ambient_occlusion = !mobile_;
	options.bloom = !mobile_;
	options.max_shadow_quality = max_shadows_;
	options.max_shadow_distance = max_shadow_distance_;
	auto parts = runtime::scene_parts(scene_view, entities_, options, problem);

	// The characters' poses: each the clip and time its snapshot says.
	std::vector<animation::AnimatorInput> animators;
	animators.reserve(view.world.entities.size());
	for (const auto &e : view.world.entities) {
		const bool survivor = e.kind == static_cast<std::uint8_t>(Kind::Survivor);
		const auto &clips = survivor ? survivor_clips_ : zombie_clips_;
		if (!clips || e.animation >= static_cast<std::uint8_t>(Clip::Count)) {
			continue;
		}
		animation::AnimatorInput in;
		in.entity = renderer::runtime_object_base + e.id;
		in.clips = clips;
		in.clip = clip_name(static_cast<Clip>(e.animation));
		in.loop = clip_loops(static_cast<Clip>(e.animation));
		animators.push_back(std::move(in));
	}
	animation_.set_animators(animators);

	std::vector<renderer::MeshBinding> meshes = std::move(parts.meshes);
	// The looks are the scene's own bindings, hidden; each character starts from a copy of one.
	const std::size_t scene_count = meshes.size();
	const auto look = [&](EntityId id) -> std::optional<renderer::MeshBinding> {
		const auto end = meshes.begin() + static_cast<std::ptrdiff_t>(scene_count);
		const auto it = std::find_if(meshes.begin(), end, [&](const renderer::MeshBinding &b) { return b.entity == id; });
		return it == end ? std::nullopt : std::optional<renderer::MeshBinding>(*it);
	};
	for (const auto &e : view.world.entities) {
		const bool survivor = e.kind == static_cast<std::uint8_t>(Kind::Survivor);
		EntityId which = survivor ? survivor_looks_[e.owner % 4] : (e.flags & flag_runner) ? runner_look_ : zombie_look_;
		if ((e.flags & flag_hurt) && hurt_look_) {
			which = hurt_look_;
		}
		auto template_look = look(which);
		if (!template_look) {
			continue;
		}
		const EntityId key = renderer::runtime_object_base + e.id;
		(void)animation_.set_time(key, static_cast<double>(e.animation_time));
		renderer::MeshBinding b = std::move(*template_look);
		b.entity = key;
		b.visible = true;
		b.world = placed(e.x, e.z, e.yaw);
		b.pose = animation_.pose(key);
		meshes.push_back(std::move(b));
	}

	// The camera: above and behind this player's survivor, easing after it.
	if (view.me_at) {
		if (!focused_) {
			focus_ = *view.me_at;
			focused_ = true;
		}
		const float k = static_cast<float>(std::clamp(seconds * 6.0, 0.0, 1.0));
		focus_ = focus_ + (*view.me_at - focus_) * k;
	}
	// A jolt moves the whole camera a few centimetres, on two rhythms so it does not read as a wobble.
	shake_time_ += seconds;
	const double jolt = static_cast<double>(shake_) * static_cast<double>(shake_) * 0.35;
	const double jx = jolt * std::sin(shake_time_ * 71.0), jz = jolt * std::sin(shake_time_ * 53.0 + 1.3);
	shake_ = std::max(0.0f, shake_ - static_cast<float>(seconds) * 3.5f);
	const std::array<double, 3> target{static_cast<double>(focus_.x) + jx, 0, static_cast<double>(focus_.z) + jz};
	const std::array<double, 3> eye{target[0], 12.5, target[2] + 7.5};
	std::array<double, 3> f{target[0] - eye[0], target[1] - eye[1], target[2] - eye[2]};
	const double fl = std::sqrt(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
	for (auto &c : f) {
		c /= fl;
	}
	// right = f x up, up' = right x f.
	std::array<double, 3> r{-f[2], 0, f[0]};
	const double rl = std::sqrt(r[0] * r[0] + r[2] * r[2]);
	r = {r[0] / rl, 0, r[2] / rl};
	const std::array<double, 3> u{r[1] * f[2] - r[2] * f[1], r[2] * f[0] - r[0] * f[2], r[0] * f[1] - r[1] * f[0]};
	WorldTransform camera;
	camera.matrix = {r[0], r[1], r[2], 0, u[0], u[1], u[2], 0, -f[0], -f[1], -f[2], 0, eye[0], eye[1], eye[2], 1};
	renderer::PerspectiveCamera lens;
	lens.vertical_fov_radians = 50.0 * std::numbers::pi / 180;
	lens.aspect_ratio = aspect;
	lens.near_plane = 0.5;
	lens.far_plane = 200;

	const renderer::FrameStamp stamp{1, 1, ++frames_};
	auto drawn = renderer::extract_frame(run_->scene(), stamp, lens, camera, meshes, parts.lights, parts.environment, false, 1,
		particles(seconds));
	if (drawn) {
		last_ = drawn.value();
	}
	return drawn;
}

std::optional<std::array<float, 2>> ArenaView::to_screen(float x, float y, float z, float width, float height) const
{
	if (!last_) {
		return std::nullopt;
	}
	const auto in_view = mul(last_->camera.view.matrix, {static_cast<double>(x), static_cast<double>(y), static_cast<double>(z), 1});
	const auto clip = mul(last_->camera.projection.matrix, in_view);
	if (clip[3] <= 1e-6) {
		return std::nullopt;
	}
	const double nx = clip[0] / clip[3], ny = clip[1] / clip[3];
	return std::array<float, 2>{static_cast<float>((nx * 0.5 + 0.5) * static_cast<double>(width)), static_cast<float>((0.5 - ny * 0.5) * static_cast<double>(height))};
}

std::optional<Vec2> ArenaView::to_ground(float sx, float sy, float width, float height) const
{
	if (!last_ || width <= 0 || height <= 0) {
		return std::nullopt;
	}
	// The ray through the pixel, from the camera's lens.
	const double nx = static_cast<double>(sx / width) * 2 - 1, ny = 1 - static_cast<double>(sy / height) * 2;
	const auto &p = last_->camera.projection.matrix;
	const double vx = nx / p[0], vy = ny / p[5]; // View space direction at z = -1.
	const auto &w = last_->camera.world.matrix;
	const std::array<double, 3> dir{w[0] * vx + w[4] * vy - w[8], w[1] * vx + w[5] * vy - w[9], w[2] * vx + w[6] * vy - w[10]};
	const std::array<double, 3> eye{w[12], w[13], w[14]};
	if (dir[1] >= -1e-6) {
		return std::nullopt;
	}
	const double t = -eye[1] / dir[1];
	return Vec2{static_cast<float>(eye[0] + dir[0] * t), static_cast<float>(eye[2] + dir[2] * t)};
}

} // namespace dead_signal
