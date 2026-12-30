#include "engine/scripting/script_world.h"

#include "engine/assets/importers.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <limits>
#include <stdexcept>

namespace engine::scripting {

namespace {

const commands::Context script_context{"scripts", 3};

physics::Vec3 to_physics(const Vector3& v) { return {static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)}; }
Vector3 from_physics(const physics::Vec3& v) { return {double(v.x), double(v.y), double(v.z)}; }
Vector3 from_scene(const Vec3& v) { return {v.x, v.y, v.z}; }
Vec3 to_scene(const Vector3& v) { return {v.x, v.y, v.z}; }

using Matrix = std::array<double, 16>; // Column-major, as WorldTransform.

Matrix trs(const Transform& t)
{
	const auto& q = t.rotation;
	const double xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z, xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z;
	const double wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;
	return {(1 - 2 * (yy + zz)) * t.scale.x, 2 * (xy + wz) * t.scale.x, 2 * (xz - wy) * t.scale.x, 0,
		2 * (xy - wz) * t.scale.y, (1 - 2 * (xx + zz)) * t.scale.y, 2 * (yz + wx) * t.scale.y, 0,
		2 * (xz + wy) * t.scale.z, 2 * (yz - wx) * t.scale.z, (1 - 2 * (xx + yy)) * t.scale.z, 0,
		t.position.x, t.position.y, t.position.z, 1};
}

Matrix multiply(const Matrix& a, const Matrix& b)
{
	Matrix r{};
	for (int column = 0; column < 4; ++column)
		for (int row = 0; row < 4; ++row) {
			double sum = 0;
			for (int k = 0; k < 4; ++k) sum += a[std::size_t(k * 4 + row)] * b[std::size_t(column * 4 + k)];
			r[std::size_t(column * 4 + row)] = sum;
		}
	return r;
}

// A point in the space a matrix maps from, given the point it maps to. Affine matrices only.
std::optional<Vector3> unmap(const Matrix& m, const Vector3& p)
{
	const double a = m[0], b = m[4], c = m[8], d = m[1], e = m[5], f = m[9], g = m[2], h = m[6], i = m[10];
	const double det = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
	if (std::abs(det) < 1e-12) return std::nullopt;
	const double x = p.x - m[12], y = p.y - m[13], z = p.z - m[14];
	return Vector3{((e * i - f * h) * x - (b * i - c * h) * y + (b * f - c * e) * z) / det,
		(-(d * i - f * g) * x + (a * i - c * g) * y - (a * f - c * d) * z) / det,
		((d * h - e * g) * x - (a * h - b * g) * y + (a * e - b * d) * z) / det};
}

Quaternion compose(const Quaternion& a, const Quaternion& b)
{
	return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
		a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}

// What engine.input knows, for the message about a name it does not.
std::string known_inputs(const gameplay::InputBindings& names)
{
	std::string text;
	const auto add = [&](std::string_view name) {
		if (text.find("'" + std::string(name) + "'") == std::string::npos) text += std::string(text.empty() ? "" : ", ") + "'" + std::string(name) + "'";
	};
	for (const auto& action : names.actions) add(action.name);
	for (const auto name : gameplay::action_names) add(name);
	for (const auto& axis : names.axes) add(axis.name);
	return text;
}

const char* cause_name(gameplay::DamageCause cause)
{
	switch (cause) {
	case gameplay::DamageCause::Weapon: return "weapon";
	case gameplay::DamageCause::Impact: return "impact";
	case gameplay::DamageCause::Script: return "script";
	case gameplay::DamageCause::Horde: return "horde";
	}
	return "unknown";
}

} // namespace

std::unique_ptr<ScriptWorld> ScriptWorld::create(Scene& scene, commands::CommandBus& bus, physics::ScenePhysics& physics,
	gameplay::Game* game, std::chrono::nanoseconds fixed_step, Setup setup)
{
	bool scripted = false;
	scene.for_each([&](const EntityView& e) {
		const auto* script = e.get<ScriptComponent>();
		scripted = script && !script->script.empty();
		return !scripted;
	});
	if (!scripted) return nullptr;
	auto world = std::unique_ptr<ScriptWorld>(new ScriptWorld(scene, bus, physics, game, std::chrono::duration<double>(fixed_step).count(), std::move(setup)));
	world->attach_new();
	return world;
}

ScriptWorld::ScriptWorld(Scene& scene, commands::CommandBus& bus, physics::ScenePhysics& physics, gameplay::Game* game, double dt, Setup setup)
	: scene_(scene), bus_(bus), physics_(physics), game_(game), dt_(dt), setup_(std::move(setup))
{
	input_names_ = setup_.input ? setup_.input : gameplay::effective_bindings({});
	runtime_ = std::make_unique<ScriptRuntime>(setup_.loader, setup_.limits, setup_.random_seed, this);
	if (setup_.record) runtime_->record(true, setup_.record_clock);
	if (setup_.keep_texts) runtime_->keep_texts();
	if (setup_.interactions) setup_.interactions->keep_events();
}

ScriptWorld::~ScriptWorld() = default;

void ScriptWorld::attach_new()
{
	// Listed first: attaching runs a script's file, which must not find the scene being read.
	std::vector<std::pair<EntityId, ScriptComponent>> fresh;
	scene_.for_each([&](const EntityView& e) {
		if (const auto* script = e.get<ScriptComponent>(); script && !script->script.empty() && !runtime_->has_instance(e.id())) fresh.emplace_back(e.id(), *script);
	});
	for (const auto& [id, component] : fresh) {
		std::string name = setup_.names ? setup_.names(component.script) : std::string();
		if (name.empty()) name = "/Game/" + component.script.path;
		// A script that cannot load is reported by the runtime; the entity simply runs nothing.
		if (runtime_->attach(id, name, overrides_of(component, setup_.names))) waiting_.insert(id);
	}
}

void ScriptWorld::set_input(const gameplay::InputFrame& input)
{
	// Presses stay until a tick has seen them, named ones too (while the names are the same); so does mouse movement,
	// added up over the frames that ran no tick.
	input_.merge_later(input);
}

void ScriptWorld::take_out_input(std::string_view action) { input_.take_out(action); }

void ScriptWorld::pre_physics()
{
	const ScriptRuntime::Measuring measuring(*runtime_, ScriptRuntime::HostWork::Tick);
	++ticks_;
	clips_.clear();
	effects_.clear();
	ragdolls_.clear();
	graph_requests_.clear();
	runtime_->begin_tick(); // Every call from here to the next tick shares one budget (RuntimeLimits).
	if (deferred_.empty()) deferred_overflowed_ = false;
	const std::vector<EntityId> starting(waiting_.begin(), waiting_.end());
	waiting_.clear();
	for (const EntityId id : starting) {
		// Once the tick's budget is spent, start waits for the next tick rather than being skipped for good.
		if (runtime_->tick_spent()) waiting_.insert(id);
		else runtime_->call(id, "start");
	}
	// The events a tick over its budget could not deliver, in their order, before anything new.
	for (auto& late : std::exchange(deferred_, {}))
		if (runtime_->has_instance(late.entity)) deliver(late.entity, late.callback, std::move(late.args));
	const Value dt[] = {dt_};
	runtime_->call("tick", dt);
	input_.pressed = {};
	std::fill(input_.named_pressed.begin(), input_.named_pressed.end(), std::uint8_t{0});
	input_.use_motion(); // A tick sees the mouse's movement once: the next one only what came after.
	apply();
	forget_gone();
}

void ScriptWorld::post_physics(std::span<const gameplay::AnimationNotice> notices)
{
	const ScriptRuntime::Measuring measuring(*runtime_, ScriptRuntime::HostWork::Tick);
	// Each side hears the other, unless the game removed one of them after the step: as the game's own sensors do.
	const auto both = [&](EntityId a, EntityId b, const char* callback, std::span<const Value> rest) {
		if ((a && !exists(a)) || (b && !exists(b))) return;
		for (const auto& [self, other] : {std::pair{a, b}, std::pair{b, a}}) {
			if (!self || !runtime_->has_instance(self)) continue;
			std::vector<Value> args{EntityRef{other}};
			args.insert(args.end(), rest.begin(), rest.end());
			deliver(self, callback, std::move(args));
		}
	};
	for (const auto& event : physics_.events()) {
		using Kind = physics::CollisionEvent::Kind;
		if (event.kind == Kind::Hit) {
			const Value rest[] = {static_cast<double>(event.approach_speed), from_physics(event.point), from_physics(event.normal)};
			both(event.a, event.b, "on_hit", rest);
		} else if (event.kind == Kind::SensorBegin) {
			both(event.a, event.b, "on_trigger_enter", {});
		} else if (event.kind == Kind::SensorEnd) {
			both(event.a, event.b, "on_trigger_exit", {});
		}
	}
	if (game_) {
		for (const auto& hurt : game_->damage_taken()) {
			if (!runtime_->has_instance(hurt.target)) continue;
			deliver(hurt.target, "on_damage", {hurt.amount, std::string(cause_name(hurt.cause)), from_physics(hurt.point)});
		}
		for (const EntityId dead : game_->deaths())
			if (runtime_->has_instance(dead)) deliver(dead, "on_death", {});
	}
	for (const auto& notice : notices) {
		if (!runtime_->has_instance(notice.entity)) continue;
		deliver(notice.entity, "on_clip_event", {notice.name, from_physics(notice.point)});
	}
	// What the things of the scene had done to them, in the order it came. What these callbacks and late_tick cause comes with
	// the next tick's: two things that change each other never keep a tick from ending.
	if (setup_.interactions)
		for (auto& event : setup_.interactions->take_events()) {
			if (!exists(event.object) || !runtime_->has_instance(event.object)) continue;
			using What = gameplay::InteractionEvent::What;
			if (event.what == What::State)
				deliver(event.object, "on_object_state", {std::move(event.name), std::move(event.value), std::move(event.before)});
			else
				deliver(event.object, "on_interact", {std::move(event.name), std::string(gameplay::to_string(event.what)), EntityRef{event.actor}});
		}
	const Value dt[] = {dt_};
	runtime_->call("late_tick", dt);
	apply();
	forget_gone();
}

void ScriptWorld::stop()
{
	const ScriptRuntime::Measuring measuring(*runtime_, ScriptRuntime::HostWork::Stop);
	runtime_->clear_abort(); // A tick the debugger ended: on_stop runs all the same.
	runtime_->begin_tick(); // on_stop has a budget of its own, whatever the last tick spent.
	runtime_->call("on_stop");
	apply();
	forget_gone();
}

std::vector<std::string> ScriptWorld::take_issues() { return std::exchange(issues_, {}); }

void ScriptWorld::deliver(EntityId entity, std::string callback, std::vector<Value> args)
{
	if (!runtime_->tick_spent()) {
		runtime_->call(entity, callback, args);
		return;
	}
	// The tick's budget is spent: the event waits for the next tick, as start does, rather than being lost.
	if (deferred_.size() < max_deferred_events) {
		deferred_.push_back({entity, std::move(callback), std::move(args)});
	} else if (!deferred_overflowed_) {
		deferred_overflowed_ = true;
		issues_.push_back("Scripts ran over their budget for many ticks running: more than "
			+ std::to_string(max_deferred_events) + " events (on_hit, on_damage, on_interact...) waited, and the later ones were dropped");
	}
}

void ScriptWorld::apply()
{
	const ScriptRuntime::Measuring measuring(*runtime_, ScriptRuntime::HostWork::Apply);
	// The moves, which come every tick, apart from the removals: a transaction of moves alone is the bus's quickest.
	std::vector<commands::Command> moves, removals;
	moves.reserve(moved_.size());
	for (const auto& [id, transform] : moved_)
		if (scene_.native(id) && !destroyed_.contains(id)) moves.emplace_back(commands::SetTransform{id, transform});
	moved_.clear();
	const auto going = std::exchange(destroyed_, {});
	for (const auto* batch : {&moves, &removals}) {
		if (batch == &removals) {
			if (setup_.removing)
				for (const EntityId id : going)
					if (scene_.native(id)) setup_.removing(id);
			// A delete takes what is under it along, and one for an entity that has gone fails the whole batch: only the topmost are
			// sent. Looked up now: what a character held has just been laid down, out from under them.
			const auto goes_with_another = [&](EntityId id) {
				for (EntityId up = parent(id); up; up = parent(up))
					if (going.contains(up)) return true;
				return false;
			};
			for (const EntityId id : going)
				if (scene_.native(id) && !goes_with_another(id)) removals.emplace_back(commands::DeleteEntity{id});
		}
		for (std::size_t first = 0; first < batch->size(); first += commands::CommandBus::max_transaction) {
			const std::size_t count = std::min(batch->size() - first, commands::CommandBus::max_transaction);
			if (auto done = bus_.execute(script_context, bus_.revision(), std::span<const commands::Command>(batch->data() + first, count)); !done)
				issues_.push_back("A script's change could not be made: " + done.error().message);
		}
	}
}

void ScriptWorld::forget_gone()
{
	// An instance with events still to deliver (on_death of an entity the game removed) stays until they are.
	const auto has_events = [this](EntityId id) {
		return std::any_of(deferred_.begin(), deferred_.end(), [id](const DeferredEvent& event) { return event.entity == id; });
	};
	for (const EntityId id : runtime_->instances())
		if (!scene_.native(id) && !has_events(id)) {
			runtime_->detach(id);
			waiting_.erase(id);
		}
}

std::optional<EntityRecord> ScriptWorld::record(EntityId entity) const
{
	if (destroyed_.contains(entity)) return std::nullopt;
	auto found = scene_.inspect(entity);
	if (found)
		if (const auto moved = moved_.find(entity); moved != moved_.end()) found->transform = moved->second;
	return found;
}

Transform ScriptWorld::transform_of(EntityId entity) const
{
	if (const auto moved = moved_.find(entity); moved != moved_.end()) return moved->second;
	return scene_.local_transform(entity).value();
}

std::array<double, 16> ScriptWorld::world_matrix(EntityId entity) const
{
	// Up the parents, with what scripts set and the scene has not seen yet.
	Matrix world = trs(transform_of(entity));
	for (EntityId up = parent(entity); up; up = parent(up)) world = multiply(trs(transform_of(up)), world);
	return world;
}

gameplay::Game& ScriptWorld::game() const
{
	if (!game_) throw std::runtime_error("this scene runs no game: give an entity a game_mode or player behavior");
	return *game_;
}

// ---- Entities ----

bool ScriptWorld::exists(EntityId entity) const { return entity && !destroyed_.contains(entity) && scene_.native(entity) != 0; }

std::string ScriptWorld::name(EntityId entity) const { return record(entity)->name; }

EntityId ScriptWorld::find(std::string_view name) const
{
	const auto standing = [this](EntityId id) { return !destroyed_.contains(id); };
	const auto revision = scene_.structure_revision();
	if (names_revision_ == revision) {
		const auto found = by_name_.find(std::string(name));
		if (found == by_name_.end()) return 0;
		const auto first = std::ranges::find_if(found->second, standing);
		return first == found->second.end() ? 0 : *first;
	}
	// The first look after a change goes through the names; from the second on an index of them answers, so neither a
	// script that looks once a change nor one that looks every tick pays for the other.
	if (searched_revision_ == revision) {
		by_name_.clear();
		scene_.for_each([&](const EntityView& e) { by_name_[e.name()].push_back(e.id()); });
		names_revision_ = revision;
		return find(name);
	}
	searched_revision_ = revision;
	EntityId found = 0;
	scene_.for_each([&](const EntityView& e) {
		if (e.name() == name && standing(e.id())) found = e.id();
		return found == 0;
	});
	return found;
}

EntityId ScriptWorld::parent(EntityId entity) const { return scene_.parent_of(entity).value(); }

std::vector<EntityId> ScriptWorld::children(EntityId entity) const
{
	std::vector<EntityId> kids;
	if (const auto* under = scene_.children_of(entity))
		std::ranges::copy_if(*under, std::back_inserter(kids), [this](EntityId id) { return !destroyed_.contains(id); });
	return kids;
}

LocalTransform ScriptWorld::local(EntityId entity) const
{
	const Transform t = transform_of(entity);
	return {from_scene(t.position), {t.rotation.x, t.rotation.y, t.rotation.z, t.rotation.w}, from_scene(t.scale)};
}

void ScriptWorld::set_local(EntityId entity, const LocalTransform& transform)
{
	const auto& q = transform.rotation;
	const double length = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
	const bool finite = std::isfinite(transform.position.x) && std::isfinite(transform.position.y) && std::isfinite(transform.position.z) &&
		std::isfinite(transform.scale.x) && std::isfinite(transform.scale.y) && std::isfinite(transform.scale.z) && std::isfinite(length);
	if (!finite || length < 1e-9) throw std::runtime_error("a position, rotation or scale must be finite, and a rotation not zero");
	if (std::abs(transform.scale.x) < 1e-8 || std::abs(transform.scale.y) < 1e-8 || std::abs(transform.scale.z) < 1e-8)
		throw std::runtime_error("a scale of 0 cannot be undone: use a small number");
	Transform t;
	t.position = to_scene(transform.position);
	t.rotation = {q.x / length, q.y / length, q.z / length, q.w / length};
	t.scale = to_scene(transform.scale);
	moved_[entity] = t;
}

Vector3 ScriptWorld::world_position(EntityId entity) const
{
	const auto m = world_matrix(entity);
	return {m[12], m[13], m[14]};
}

Quaternion ScriptWorld::world_rotation(EntityId entity) const
{
	Quaternion q = local(entity).rotation;
	for (EntityId up = parent(entity); up; up = parent(up)) q = compose(local(up).rotation, q);
	return q;
}

void ScriptWorld::set_world_position(EntityId entity, const Vector3& position)
{
	auto t = local(entity);
	const EntityId up = parent(entity);
	if (!up) {
		t.position = position;
	} else {
		const auto there = unmap(world_matrix(up), position);
		if (!there) throw std::runtime_error("its parent is scaled to nothing, so it has no position to take");
		t.position = *there;
	}
	set_local(entity, t);
}

EntityId ScriptWorld::spawn(EntityId original, const Vector3& position, const Quaternion& rotation)
{
	// What scripts changed first, so the copy is of the entity as they see it.
	apply();
	auto copied = bus_.execute(script_context, bus_.revision(), commands::Command(commands::DuplicateEntity{original, "", false}));
	if (!copied) throw std::runtime_error("cannot copy entity " + std::to_string(original) + ": " + copied.error().message);
	const EntityId copy = copied.value().created.front();
	auto placed = record(copy)->transform;
	placed.position = to_scene(position);
	const double length = std::sqrt(rotation.x * rotation.x + rotation.y * rotation.y + rotation.z * rotation.z + rotation.w * rotation.w);
	if (length > 1e-9) placed.rotation = {rotation.x / length, rotation.y / length, rotation.z / length, rotation.w / length};
	const commands::Command place[] = {commands::SetParent{copy, 0}, commands::SetTransform{copy, placed}};
	if (auto done = bus_.execute(script_context, bus_.revision(), std::span<const commands::Command>(place)); !done)
		throw std::runtime_error("cannot place the copy of entity " + std::to_string(original) + ": " + done.error().message);
	attach_new();
	return copy;
}

void ScriptWorld::destroy(EntityId entity)
{
	// With what is under it, as the scene deletes a subtree; but what a character holds, a child of theirs meanwhile, is laid down.
	std::vector<EntityId> going{entity};
	for (std::size_t i = 0; i < going.size(); ++i) {
		const auto holding = setup_.interactions ? setup_.interactions->actor(going[i]).holding : std::array<EntityId, 2>{};
		for (const EntityId child : children(going[i]))
			if (std::ranges::find(holding, child) == holding.end()) going.push_back(child);
	}
	for (const EntityId id : going) {
		moved_.erase(id);
		destroyed_.insert(id);
	}
}

// ---- Physics ----

std::optional<RayHit> ScriptWorld::raycast(const Vector3& origin, const Vector3& direction, double distance, EntityId ignore) const
{
	const double length = std::hypot(direction.x, direction.y, direction.z);
	if (!(length > 0) || !std::isfinite(length)) throw std::runtime_error("a ray needs a direction that is not zero");
	if (!(distance > 0) || !std::isfinite(distance)) throw std::runtime_error("a ray needs a distance above 0");
	physics::RaycastFilter filter;
	filter.ignore = ignore;
	const auto hit = physics_.raycast(to_physics(origin), to_physics({direction.x / length, direction.y / length, direction.z / length}),
		static_cast<float>(distance), filter);
	if (!hit) return std::nullopt;
	return RayHit{hit->entity, from_physics(hit->point), from_physics(hit->normal), double(hit->distance)};
}

bool ScriptWorld::apply_impulse(EntityId entity, const Vector3& impulse, const Vector3& point)
{
	return physics_.apply_impulse(entity, to_physics(impulse), to_physics(point));
}

std::optional<Vector3> ScriptWorld::velocity(EntityId entity) const
{
	const auto state = physics_.body_state(entity);
	if (!state) return std::nullopt;
	return from_physics(state->linear_velocity);
}

bool ScriptWorld::set_velocity(EntityId entity, const Vector3& velocity) { return physics_.set_linear_velocity(entity, to_physics(velocity)); }

bool ScriptWorld::is_dynamic(EntityId entity) const
{
	const auto state = physics_.body_state(entity);
	return state && state->type == physics::BodyType::Dynamic;
}

// ---- Input ----

// A name the game's bindings have but this tick's input does not (input from elsewhere, such as Android's touch, or
// none yet) is up, and its axis 0. A name nobody has is a mistake in the script.
bool ScriptWorld::held(std::string_view action) const
{
	if (const auto down = input_.down(action)) return *down;
	if (input_names_->action_index(action)) return false;
	throw std::runtime_error("there is no action '" + std::string(action) + "': " + known_inputs(*input_names_));
}
bool ScriptWorld::pressed(std::string_view action) const
{
	if (const auto down = input_.went_down(action)) return *down;
	if (input_names_->action_index(action)) return false;
	throw std::runtime_error("there is no action '" + std::string(action) + "': " + known_inputs(*input_names_));
}
double ScriptWorld::axis(std::string_view name) const
{
	if (const auto value = input_.axis(name)) return double(*value);
	if (input_names_->axis_index(name)) return 0;
	throw std::runtime_error("there is no axis '" + std::string(name) + "': " + known_inputs(*input_names_));
}

// ---- Animation, effects, ragdolls ----

void ScriptWorld::play_clip(EntityId entity, std::string_view clip, double blend_seconds, bool loop)
{
	if (!std::isfinite(blend_seconds) || blend_seconds < 0) throw std::runtime_error("a blend time is 0 or more seconds");
	clips_.push_back({entity, std::string(clip), blend_seconds, loop});
}

void ScriptWorld::fire_effect(EntityId entity, const Vector3& point, const Vector3& direction, double strength)
{
	const auto found = record(entity);
	if (!found->components.emitter) throw std::runtime_error(found->name + " has no particle emitter to fire");
	effects_.push_back({entity, to_physics(point), to_physics(direction), std::isfinite(strength) ? std::max(strength, 0.0) : 1.0});
}

void ScriptWorld::ragdoll(EntityId entity)
{
	const auto found = record(entity);
	if (!found->components.ragdoll) throw std::runtime_error(found->name + " has no Ragdoll component");
	ragdolls_.push_back(entity);
}

// ---- Animation graphs (Milestone 11) ----

namespace {
const char* kind_name(GraphParamKind kind)
{
	switch (kind) {
	case GraphParamKind::Number: return "a number";
	case GraphParamKind::Bool: return "a bool";
	case GraphParamKind::Trigger: return "a trigger";
	}
	return "a parameter";
}
} // namespace

std::optional<GraphView> ScriptWorld::graph_of(EntityId entity) const
{
	const auto found = record(entity);
	if (!found) throw std::runtime_error("entity " + std::to_string(entity) + " no longer exists");
	if (!found->components.animator) throw std::runtime_error(found->name + " has no Animator");
	if (found->components.animator->graph.empty()) throw std::runtime_error(found->name + "'s Animator has no animation graph");
	if (!setup_.graphs) return std::nullopt;
	auto graph = setup_.graphs(entity);
	if (graph && graph->broken)
		throw std::runtime_error(found->name + "'s animation graph could not be used (see the run's problems); it plays its clip instead");
	return graph;
}

void ScriptWorld::write_graph(EntityId entity, std::string_view name, GraphParamKind kind, double value)
{
	if (const auto graph = graph_of(entity)) {
		const auto param = std::ranges::find(graph->params, name, &GraphView::Param::name);
		if (param == graph->params.end()) {
			std::string known;
			for (const auto& p : graph->params) known += (known.empty() ? "" : ", ") + p.name;
			throw std::runtime_error("the animation graph of " + this->name(entity) + " has no parameter '" + std::string(name) + "'" +
				(known.empty() ? std::string() : ": " + known));
		}
		if (param->kind != kind)
			throw std::runtime_error("parameter '" + std::string(name) + "' is " + kind_name(param->kind) + ", not " + kind_name(kind));
		if (param->fed)
			throw std::runtime_error("parameter '" + std::string(name) + "' is set by " + this->name(entity) +
				"'s character every tick (from character.*); a script cannot write it");
	}
	graph_requests_.push_back({entity, std::string(name), kind, value});
}

void ScriptWorld::set_graph_param(EntityId entity, std::string_view name, double value)
{
	if (!std::isfinite(value)) throw std::runtime_error("parameter '" + std::string(name) + "' needs a finite number");
	write_graph(entity, name, GraphParamKind::Number, value);
}
void ScriptWorld::set_graph_param(EntityId entity, std::string_view name, bool value)
{
	write_graph(entity, name, GraphParamKind::Bool, value ? 1.0 : 0.0);
}
void ScriptWorld::graph_trigger(EntityId entity, std::string_view name)
{
	write_graph(entity, name, GraphParamKind::Trigger, 1.0);
}

std::optional<GraphParamValue> ScriptWorld::graph_param(EntityId entity, std::string_view name) const
{
	const auto graph = graph_of(entity);
	if (!graph) return std::nullopt;
	const auto param = std::ranges::find(graph->params, name, &GraphView::Param::name);
	if (param == graph->params.end())
		throw std::runtime_error("the animation graph of " + this->name(entity) + " has no parameter '" + std::string(name) + "'");
	GraphParamValue now{param->kind != GraphParamKind::Number, param->value};
	// What this call wrote and the host has not carried out yet, as reads see a script's other changes at once.
	for (const auto& request : graph_requests_)
		if (request.entity == entity && request.name == name) now.value = request.value;
	return now;
}

std::optional<std::string> ScriptWorld::graph_state(EntityId entity) const
{
	const auto graph = graph_of(entity);
	if (!graph) return std::nullopt;
	return graph->state;
}

// ---- The game ----

int ScriptWorld::score() const { return game().hud().score; }
void ScriptWorld::add_score(int points, std::string_view message) { game().add_score(points, message); }
namespace {
horde::HordeWorld &the_horde(gameplay::Game &game)
{
	if (!game.horde()) throw std::runtime_error("This scene has no horde: add a horde_spawner behavior to an entity");
	return *game.horde();
}
} // namespace
std::size_t ScriptWorld::horde_alive() const { return the_horde(game()).alive(); }
std::uint64_t ScriptWorld::horde_kills() const
{
	(void)the_horde(game());
	return game().counters().horde_kills;
}
std::size_t ScriptWorld::horde_spawn(EntityId spawner, std::size_t count)
{
	(void)the_horde(game());
	const auto &spawners = game().horde_spawners();
	if (std::find(spawners.begin(), spawners.end(), spawner) == spawners.end()) throw std::runtime_error("That entity is not a horde spawner");
	return game().spawn_horde(spawner, count);
}
void ScriptWorld::horde_set_spawning(EntityId spawner, bool on)
{
	(void)the_horde(game());
	if (!game().set_horde_spawning(spawner, on)) throw std::runtime_error("That entity is not a horde spawner");
}
std::size_t ScriptWorld::horde_damage(const Vector3& center, double radius, double amount)
{
	(void)the_horde(game());
	return game().damage_horde({float(center.x), float(center.y), float(center.z)}, radius, amount);
}
void ScriptWorld::horde_kill_all() { the_horde(game()).kill_all(); }
namespace {
const gameplay::CharacterState& the_character(const gameplay::Game* game, const ScriptWorld& world, EntityId entity)
{
	const auto* state = game ? game->character(entity) : nullptr;
	if (!state) throw std::runtime_error(world.name(entity) + " is no character: give it a character_mover behavior");
	return *state;
}
} // namespace
void ScriptWorld::character_move(EntityId entity, double x, double z)
{
	(void)the_character(game_, *this, entity);
	if (!std::isfinite(x) || !std::isfinite(z)) throw std::runtime_error("a character's velocity is two finite numbers");
	game_->character_move(entity, x, z);
}
void ScriptWorld::character_jump(EntityId entity)
{
	(void)the_character(game_, *this, entity);
	game_->character_jump(entity);
}
bool ScriptWorld::character_grounded(EntityId entity) const { return the_character(game_, *this, entity).grounded; }
Vector3 ScriptWorld::character_velocity(EntityId entity) const { return from_physics(the_character(game_, *this, entity).velocity); }
namespace {
gameplay::ThirdPersonCamera& the_camera(gameplay::Game* game)
{
	auto* camera = game ? game->third_person_camera() : nullptr;
	if (!camera) throw std::runtime_error("This scene has no third-person camera: give a camera a third_person_camera behavior and something to follow");
	return *camera;
}
void check_finite(double a, double b, const char* what)
{
	if (!std::isfinite(a) || !std::isfinite(b)) throw std::runtime_error(std::string("the camera's ") + what + " are two finite numbers");
}
} // namespace
// 0 (nil in Lua) once the entity is gone.
EntityId ScriptWorld::camera_entity() const
{
	(void)the_camera(game_);
	const EntityId camera = game_->third_person_camera_entity();
	return exists(camera) ? camera : 0;
}
EntityId ScriptWorld::camera_target() const
{
	(void)the_camera(game_);
	const EntityId target = game_->third_person_target();
	return exists(target) ? target : 0;
}
void ScriptWorld::camera_set_target(EntityId target)
{
	(void)the_camera(game_);
	const EntityId camera = game_->third_person_camera_entity();
	for (EntityId at = exists(target) ? target : 0; at != 0; at = scene_.parent_of(at).value_or(0))
		if (at == camera) throw std::runtime_error("the third-person camera cannot follow itself or anything under it");
	if (!exists(target) || !game_->set_third_person_target(target))
		throw std::runtime_error("the third-person camera cannot follow entity " + std::to_string(target) + ": it is not an entity of the scene");
}
double ScriptWorld::camera_yaw() const { return the_camera(game_).state().yaw; }
double ScriptWorld::camera_pitch() const { return the_camera(game_).state().pitch; }
void ScriptWorld::camera_turn(double yaw, double pitch)
{
	auto& camera = the_camera(game_);
	check_finite(yaw, pitch, "turns");
	camera.turn(yaw, pitch);
}
void ScriptWorld::camera_set_angles(double yaw, double pitch)
{
	auto& camera = the_camera(game_);
	check_finite(yaw, pitch, "angles");
	camera.set_angles(yaw, pitch);
}
void ScriptWorld::camera_switch_shoulder() { the_camera(game_).switch_shoulder(); }
double ScriptWorld::camera_side() const { return the_camera(game_).state().side; }
double ScriptWorld::camera_distance() const { return the_camera(game_).settings().distance; }
void ScriptWorld::camera_set_distance(double distance)
{
	auto& camera = the_camera(game_);
	if (!std::isfinite(distance) || distance < 0 || distance > gameplay::ThirdPersonCamera::max_distance)
		throw std::runtime_error("the camera's distance is a number of metres from 0 to " +
			std::to_string(static_cast<int>(gameplay::ThirdPersonCamera::max_distance)));
	camera.set_distance(distance);
}
Vector3 ScriptWorld::camera_forward() const
{
	const double yaw = the_camera(game_).state().yaw;
	return {-std::sin(yaw), 0, -std::cos(yaw)};
}
Vector3 ScriptWorld::camera_position() const
{
	const auto& state = the_camera(game_).state();
	if (state.started) return {state.position.x, state.position.y, state.position.z};
	return world_position(game_->third_person_camera_entity());
}

// ---- Interactions (Milestone 14, slice 4) ----

namespace {
template <class Items, class Name>
std::string listed(const Items& items, Name name, const char* last = " and ")
{
	std::string text;
	for (std::size_t i = 0; i < items.size(); ++i) text += (i == 0 ? "" : i + 1 == items.size() ? last : ", ") + std::string(name(items[i]));
	return text;
}
} // namespace

const assets::ObjectData& ScriptWorld::object_file(EntityId entity)
{
	if (setup_.interactions) setup_.interactions->refresh();
	const auto data = setup_.interactions ? setup_.interactions->data(entity) : nullptr;
	if (data) return *data; // The thing keeps it.
	const auto view = scene_.view(entity);
	if (view && view->get<InteractComponent>())
		throw std::runtime_error("the object file of '" + name(entity) + "' could not be read: the run's problems say why");
	throw std::runtime_error("'" + name(entity) + "' is not an interactive object: its entity needs an INTERACT record that names an .object file (docs/INTERACTIONS.md in the engine's folder, or the MCP guide's topic interactions)");
}

void ScriptWorld::check_character(EntityId actor) const
{
	if (game_ && game_->character_status(actor)) return;
	const auto found = record(actor);
	if (game_ && found)
		for (const auto& behavior : found->components.behaviors)
			if (behavior.type == "player" || behavior.type == "character_mover") return; // It is one, and cannot do anything now.
	throw std::runtime_error("'" + name(actor) + "' is no character that can do anything: give it a character_mover or player behavior, or pass engine.game.controlled()");
}

void ScriptWorld::check_request(EntityId actor, EntityId object, std::string_view action)
{
	check_character(actor);
	const auto& data = object_file(object);
	if (data.action(action)) return;
	throw std::runtime_error("'" + name(object) + "' has no action '" + std::string(action) + "'" +
		(data.actions.empty() ? std::string(": its file has none") : (data.actions.size() == 1 ? "; it has " : "; its actions are ") + listed(data.actions, [](const auto& a) { return a.id; })));
}

InteractAnswer ScriptWorld::reply(EntityId actor, EntityId object, std::string_view action, const gameplay::InteractionAnswer& answer) const
{
	if (answer) return {};
	return {false, gameplay::to_string(answer.refusal), setup_.interactions->explain(actor, object, action, answer)};
}

InteractAnswer ScriptWorld::interact_can(EntityId actor, EntityId object, std::string_view action)
{
	apply(); // What scripts moved and destroyed counts.
	check_request(actor, object, action);
	return reply(actor, object, action, setup_.interactions->can(actor, object, action));
}
InteractAnswer ScriptWorld::interact_use(EntityId actor, EntityId object, std::string_view action)
{
	apply();
	check_request(actor, object, action);
	return reply(actor, object, action, setup_.interactions->use(actor, object, action));
}
bool ScriptWorld::interact_cancel(EntityId actor)
{
	check_character(actor);
	apply();
	return setup_.interactions && setup_.interactions->cancel(actor);
}
std::optional<InteractNow> ScriptWorld::interact_current(EntityId actor, std::string_view channel)
{
	if (!channel.empty() && channel != "body" && channel != "hands")
		throw std::runtime_error("engine.interact.current takes \"body\" or \"hands\", or neither for what was begun last: '" + std::string(channel) + "' is not one");
	check_character(actor);
	if (!setup_.interactions) return std::nullopt;
	const auto now = setup_.interactions->actor(actor);
	const bool hands = channel.empty() ? now.hands.object && now.hands.request > now.body.request : channel == "hands";
	const auto& does = hands ? now.hands : now.body;
	if (!does.object || does.step == gameplay::InteractionStep::None) return std::nullopt;
	return InteractNow{exists(does.object) ? does.object : 0, does.action, gameplay::to_string(does.step), now.posture, does.leaving};
}
EntityId ScriptWorld::interact_target() const
{
	const EntityId target = setup_.chooser ? setup_.chooser->offer().target : 0;
	return exists(target) ? target : 0;
}
EntityId ScriptWorld::interact_held(EntityId actor, std::string_view hand)
{
	if (!hand.empty() && hand != "left" && hand != "right")
		throw std::runtime_error("engine.interact.held takes \"left\" or \"right\", or neither for what was taken last: '" + std::string(hand) + "' is not one");
	check_character(actor);
	if (!setup_.interactions) return 0;
	const auto holding = setup_.interactions->actor(actor).holding;
	EntityId thing = hand == "left" ? holding[0] : hand == "right" ? holding[1] : 0;
	if (hand.empty()) {
		std::uint64_t last = 0;
		for (const EntityId one : holding)
			if (const auto by = one ? setup_.interactions->held(one) : std::nullopt; by && by->serial >= last) {
				last = by->serial;
				thing = one;
			}
	}
	return exists(thing) ? thing : 0;
}
void ScriptWorld::interact_suspend(std::string_view reason)
{
	if (reason.empty()) throw std::runtime_error("engine.interact.suspend needs a reason, such as \"talking\": resume takes the same one back");
	if (setup_.chooser) setup_.chooser->suspend(reason);
}
void ScriptWorld::interact_resume(std::string_view reason)
{
	if (reason.empty()) throw std::runtime_error("engine.interact.resume needs the reason that suspend was given");
	if (setup_.chooser) setup_.chooser->resume(reason);
}
EntityId ScriptWorld::interact_find(std::string_view key)
{
	if (!setup_.interactions || key.empty()) return 0;
	setup_.interactions->refresh();
	const EntityId found = setup_.interactions->find(key);
	return exists(found) ? found : 0;
}
namespace {
[[noreturn]] void no_such_state(const std::string& whose, const assets::ObjectData& data, std::string_view state)
{
	throw std::runtime_error("'" + whose + "' has no state '" + std::string(state) + "'" +
		(data.states.empty() ? std::string(": its file has none") : (data.states.size() == 1 ? "; it has " : "; its states are ") + listed(data.states, [](const auto& s) { return s.name; })));
}
} // namespace
std::string ScriptWorld::object_state(EntityId entity, std::string_view name)
{
	const auto& data = object_file(entity);
	auto value = setup_.interactions->state(entity, name);
	if (!value) no_such_state(this->name(entity), data, name);
	return std::move(*value);
}
void ScriptWorld::set_object_state(EntityId entity, std::string_view name, std::string_view value, bool at_once)
{
	apply();
	const auto& data = object_file(entity);
	const auto* state = data.state(name);
	if (!state) no_such_state(this->name(entity), data, name);
	if (!setup_.interactions->set_state(entity, name, value, at_once))
		throw std::runtime_error("the state '" + std::string(name) + "' of '" + this->name(entity) + "' is never '" + std::string(value) + "': it is " +
			listed(state->values, [](const auto& v) { return v; }, " or "));
}

void ScriptWorld::announce(std::string_view message) { game().announce(message); }
void ScriptWorld::damage(EntityId entity, double amount, const Vector3& point) { game().damage(entity, amount, to_physics(point)); }
std::optional<double> ScriptWorld::health(EntityId entity) const { return game_ ? game_->health(entity) : std::nullopt; }
double ScriptWorld::time_left() const
{
	// Without a time limit (a game of characters alone) time never runs out: math.huge.
	const auto hud = game().hud();
	return hud.timed ? hud.time_remaining : std::numeric_limits<double>::infinity();
}
void ScriptWorld::add_time(double seconds) { game().add_time(seconds); }
void ScriptWorld::give_ammo(int rounds) { game().give_ammo(rounds); }
int ScriptWorld::targets_left() const { return game().hud().targets_remaining; }
std::vector<EntityId> ScriptWorld::targets() const
{
	auto standing = game().standing_targets();
	std::erase_if(standing, [&](EntityId id) { return destroyed_.contains(id); });
	return standing;
}
EntityId ScriptWorld::player() const { return game_ ? game_->player() : 0; }
EntityId ScriptWorld::controlled() const
{
	// 0 (nil in Lua) once a script has destroyed it, too.
	const EntityId entity = game_ ? game_->controlled() : 0;
	return exists(entity) ? entity : 0;
}
std::string ScriptWorld::phase() const { return game_ ? gameplay::to_string(game_->phase()) : "none"; }
void ScriptWorld::win() { game().win(); }
void ScriptWorld::lose() { game().lose(); }

// ---- Scenes ----

void ScriptWorld::load_scene(std::string_view scene)
{
	// As Game.project names scenes: a .scene file inside the project, '/'-separated. Whether it is there is the host's to find.
	const auto normalized = assets::normalize_asset_path(scene);
	if (!normalized || normalized.value() != scene || !scene.ends_with(".scene"))
		throw std::runtime_error("load_scene takes a scene of the project, '/'-separated, such as \"levels/two.scene\": '" + std::string(scene) + "' is not one");
	scene_request_ = std::string(scene);
}

} // namespace engine::scripting
