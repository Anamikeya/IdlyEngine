#include "engine/gameplay/interaction_choice.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace engine::gameplay {
namespace {

using PVec3 = physics::Vec3;
using Kind = assets::ObjectAction::Kind;
using Step = InteractionStep;

constexpr double eighth = std::numbers::pi / 4;
constexpr double beside = 0.9;         // m: what is so near is within reach behind the back too.
constexpr double ahead_at_least = 0.2; // The cosine of how far to the side one may be that is not.
constexpr double blocked = 0.4;        // Added to the score of a thing nothing can be done with just now.
constexpr float hips = 0.9f;            // m above the floor.
constexpr float into = 0.10f;          // m a focus may lie inside something: a switch in its wall.
constexpr float tap_far = 20;           // m a tap is followed: the longest way to a thing, and the camera's distance.

struct Box {
	double low[3]{1e30, 1e30, 1e30}, high[3]{-1e30, -1e30, -1e30};
	void add(const std::array<double, 16>& m, double x, double y, double z)
	{
		for (std::size_t i = 0; i < 3; ++i) {
			const double v = m[i] * x + m[4 + i] * y + m[8 + i] * z + m[12 + i];
			low[i] = std::min(low[i], v);
			high[i] = std::max(high[i], v);
		}
	}
	void add(const std::array<double, 16>& m, const Vec3& a, const Vec3& b)
	{
		for (int k = 0; k < 8; ++k) {
			add(m, k & 1 ? a.x : b.x, k & 2 ? a.y : b.y, k & 4 ? a.z : b.z);
		}
	}
};

// Where a world point is in the space of a matrix; the point itself for one that is flat.
PVec3 local_to(const std::array<double, 16>& m, const double (&at)[3])
{
	const double x = at[0] - m[12], y = at[1] - m[13], z = at[2] - m[14];
	const auto cross = [&](std::size_t a, std::size_t b, std::size_t row) {
		const std::size_t i = (row + 1) % 3, j = (row + 2) % 3;
		return m[a + i] * m[b + j] - m[a + j] * m[b + i];
	};
	const double whole = m[0] * cross(4, 8, 0) + m[1] * cross(4, 8, 1) + m[2] * cross(4, 8, 2);
	if (std::abs(whole) < 1e-12) {
		return {};
	}
	const auto along = [&](std::size_t a, std::size_t b) { return float((x * cross(a, b, 0) + y * cross(a, b, 1) + z * cross(a, b, 2)) / whole); };
	return {along(4, 8), along(8, 0), along(0, 4)};
}

} // namespace

InteractionChooser::InteractionChooser(Interactions& things, const Scene& scene, const physics::ScenePhysics& physics, Game& game, physics::BoundsSource bounds)
	: things_(things), scene_(scene), physics_(physics), game_(game), bounds_(std::move(bounds))
{
}

void InteractionChooser::resume(std::string_view reason)
{
	if (const auto found = reasons_.find(reason); found != reasons_.end()) {
		reasons_.erase(found);
	}
}

InteractionChooser::Taken InteractionChooser::tick(const InputFrame& input)
{
	++ticks_;
	std::erase_if(room_, [&](const Room& n) { return ticks_ - n.tick >= room_asks; });
	Taken taken;
	const EntityId person = game_.controlled();
	if (suspended() || !person || game_.phase() != GamePhase::Playing || !game_.character_status(person)) {
		offer_ = {};
		shown_.clear();
		before_ = 0;
		marked_.reset();
		picked_.reset();
		lately_.clear();
		room_.clear();
		return taken;
	}
	if (whose_ != person) {
		lately_.clear();
		room_.clear();
		whose_ = person;
	}
	if (const auto now = lens(person)) {
		if (lately_.size() == tap_cameras) {
			lately_.pop_back();
		}
		lately_.insert(lately_.begin(), *now);
	} else {
		lately_.clear();
	}
	const auto look = [&] {
		if (read_on(person)) {
			return;
		}
		choose(person);
		add_neighbours(person);
		add_held(person);
		ways_out(person);
		mark();
	};
	look();
	if (input.line) {
		do_line(person, *input.line);
		look();
	} else if (input.tap) {
		do_tap(person, *input.tap);
		look();
	}
	if (offer_.page) {
		taken = {input.went_down(interact_action).value_or(false), input.went_down(interact_next_action).value_or(false), input.went_down(put_down_action).value_or(false)};
		if (taken.put_down) {
			shut(person);
		} else if (taken.next) {
			turn(person, -1);
		} else if (taken.interact && offer_.page->number < offer_.page->count) {
			turn(person, 1);
		} else if (taken.interact) {
			shut(person);
		}
		look();
		return taken;
	}
	if (just_shut()) {
		// The second of two that were to shut it, whichever it is: not for what is behind the page.
		return {input.went_down(interact_action).value_or(false), input.went_down(interact_next_action).value_or(false), input.went_down(put_down_action).value_or(false)};
	}
	if (input.went_down(interact_next_action).value_or(false)) {
		taken.next = next();
	}
	if (input.went_down(put_down_action).value_or(false) && put_down(person)) {
		taken.put_down = true;
		look();
	}
	if (input.went_down(interact_action).value_or(false)) {
		// What only goes on by itself has no use for a press, but for the second of two in haste.
		const bool haste = pressed_ && ticks_ - pressed_ <= choice_haste;
		if (!offer_.lines.empty() || !offer_.way_out.empty()) {
			taken.interact = true;
			act(person);
			look();
		} else {
			taken.interact = haste;
		}
	}
	return taken;
}

std::optional<PVec3> InteractionChooser::focus_of(EntityId object, const assets::ObjectData& data)
{
	if (data.point("focus")) {
		if (const auto p = things_.point(object, "focus")) {
			return p->at;
		}
	}
	const auto world = scene_.world_transform(object);
	if (!world) {
		return std::nullopt;
	}
	auto known = middles_.find(object);
	if (const auto moved = things_.parts_moved(object); known == middles_.end() || known->second.moved != moved) {
		// Measured again only when a part of it has moved: what it is made of, but for the things of their own that stand or lie in it.
		Box box, solid;
		std::vector<EntityId> waiting{object};
		for (std::size_t i = 0; i < waiting.size(); ++i) {
			const auto view = scene_.view(waiting[i]);
			const auto at = view ? scene_.world_transform(waiting[i]) : std::nullopt;
			if (!at || (i && view->get<InteractComponent>())) {
				continue;
			}
			if (const auto* mesh = view->get<MeshComponent>()) {
				std::string problem;
				const auto model = mesh->mesh_asset.empty() ? std::optional(physics::ModelBounds{{-0.5, -0.5, -0.5}, {0.5, 0.5, 0.5}})
					: bounds_                               ? bounds_(mesh->mesh_asset, problem)
															: std::nullopt;
				if (model) {
					box.add(at->matrix, model->low, model->high);
				}
			}
			for (const ColliderComponent& c : view->colliders()) {
				if (!c.sensor && (c.shape == ColliderShape::Box || c.shape == ColliderShape::Sphere || c.shape == ColliderShape::Capsule)) {
					const Vec3 half = c.shape == ColliderShape::Box ? c.half_extents : Vec3{c.radius, c.radius + (c.shape == ColliderShape::Capsule ? c.half_height : 0), c.radius};
					solid.add(at->matrix, {c.center.x - half.x, c.center.y - half.y, c.center.z - half.z}, {c.center.x + half.x, c.center.y + half.y, c.center.z + half.z});
				}
			}
			if (const auto* children = scene_.children_of(waiting[i])) {
				waiting.insert(waiting.end(), children->begin(), children->end());
			}
		}
		const Box& size = box.low[0] <= box.high[0] ? box : solid;
		PVec3 middle{};
		if (size.low[0] <= size.high[0]) {
			middle = local_to(world->matrix, {(size.low[0] + size.high[0]) / 2, (size.low[1] + size.high[1]) / 2, (size.low[2] + size.high[2]) / 2});
		}
		known = middles_.insert_or_assign(object, Middle{middle, moved}).first;
	}
	const auto& m = world->matrix;
	const PVec3 at = known->second.at;
	const auto along = [&](std::size_t row) { return float(m[row] * double(at.x) + m[4 + row] * double(at.y) + m[8 + row] * double(at.z) + m[12 + row]); };
	return PVec3{along(0), along(1), along(2)};
}

// The focus, or else what one does it by: a drawer's middle is inside the desk around it, its handle is not.
bool InteractionChooser::seen(const Eyes& from, EntityId person, EntityId object, const assets::ObjectData& data, PVec3 focus) const
{
	if (reaches(from, person, object, focus)) {
		return true;
	}
	std::vector<std::string_view> grips, stands;
	for (const auto& action : data.actions) {
		for (const auto& hand : action.hands) {
			grips.insert(grips.end(), hand.points.begin(), hand.points.end());
		}
		stands.insert(stands.end(), action.stand.begin(), action.stand.end());
	}
	auto& tried = grips.empty() ? stands : grips;
	std::ranges::sort(tried);
	tried.erase(std::ranges::unique(tried).begin(), tried.end());
	return std::ranges::any_of(tried, [&](std::string_view name) {
		auto at = things_.point(object, name);
		if (at && grips.empty()) {
			at->at.y += hips; // Where one would stand for it.
		}
		return at && reaches(from, person, object, at->at);
	});
}

bool InteractionChooser::reaches(const Eyes& from, EntityId person, EntityId object, PVec3 focus) const
{
	const PVec3 way{focus.x - from.at.x, focus.y - from.at.y, focus.z - from.at.z};
	const float length = std::sqrt(way.x * way.x + way.y * way.y + way.z * way.z);
	if (length < into) {
		return true;
	}
	// What one sits on is not in one's own way, nor the drawer something lies in: its front hides what one bends over to see.
	std::vector<EntityId> passed;
	if (const EntityId seat = things_.actor(person).body.object) {
		passed.push_back(seat);
	}
	if (const auto in = things_.lies_in(object); in && !in->place.empty()) {
		passed.push_back(in->object);
		for (std::size_t i = passed.size() - 1; i < passed.size(); ++i) {
			for (const EntityId child : scene_.children_of(passed[i]) ? *scene_.children_of(passed[i]) : std::vector<EntityId>{}) {
				if (!scene_.view(child)->get<InteractComponent>()) {
					passed.push_back(child);
				}
			}
		}
	}
	physics::RaycastFilter others;
	others.ignore = person;
	others.beside = passed;
	const auto hit = physics_.raycast(from.at, {way.x / length, way.y / length, way.z / length}, length - into, others);
	if (!hit) {
		return true;
	}
	for (std::optional<EntityId> at = hit->entity; at && *at; at = scene_.parent_of(*at)) {
		if (*at == object) {
			return true;
		}
		if (const auto view = scene_.view(*at); view && view->get<InteractComponent>()) {
			return false;
		}
	}
	return false;
}

void InteractionChooser::choose(EntityId person)
{
	offer_ = {};
	shown_.clear();
	const auto status = game_.character_status(person);
	const auto doing = things_.actor(person);
	const auto look = things_.look(person);
	if (!look || (doing.body.object && doing.body.step != Step::Loop)) {
		return; // The target is kept in mind meanwhile.
	}
	if (picked_ && keep_picked(person, *status)) {
		return;
	}
	picked_.reset();
	struct Candidate {
		double score = 0;
		EntityId object = 0;
		PVec3 focus;
		std::shared_ptr<const assets::ObjectData> data;
	};
	std::vector<Candidate> found;
	for (const EntityId id : things_.objects()) {
		auto data = things_.data(id);
		if (!data || data->actions.empty() || things_.held(id)) {
			continue;
		}
		const auto focus = focus_of(id, *data);
		if (!focus) {
			continue;
		}
		const double x = double(focus->x) - double(look->at.x), z = double(focus->z) - double(look->at.z), up = double(focus->y) - double(look->at.y);
		const double away = std::hypot(x, z);
		if (away > choice_reach) {
			continue;
		}
		const double ahead = away > 1e-6 ? -(x * std::sin(look->yaw) + z * std::cos(look->yaw)) / away : 1;
		if (ahead < ahead_at_least && away > beside) {
			continue;
		}
		const double pitch = std::atan2(up, std::max(away, 1e-6));
		double score = away;
		if (look->first_person) {
			// One looks at what one means: the whole angle counts.
			const double cos = std::cos(pitch) * std::cos(look->pitch) * ahead + std::sin(pitch) * std::sin(look->pitch);
			score += 1.2 * std::acos(std::clamp(cos, -1.0, 1.0)) / eighth;
		} else {
			// The camera is behind the character and looks past it: up and down it says less.
			score += 0.8 * std::acos(std::clamp(ahead, -1.0, 1.0)) / eighth + 0.2 * std::abs(pitch - look->pitch) / eighth;
		}
		found.push_back({id == before_ ? score * choice_keep : score, id, *focus, std::move(data)});
	}
	std::ranges::sort(found, [](const Candidate& a, const Candidate& b) { return a.score != b.score ? a.score < b.score : a.object < b.object; });
	std::size_t rays = 0;
	double best = std::numeric_limits<double>::max();
	const Candidate* chosen = nullptr;
	std::vector<InteractionLine> its;
	for (const Candidate& c : found) {
		if (rays == choice_rays || c.score >= best) {
			break;
		}
		if (!usable(person, c.object, *c.data)) {
			continue; // Nothing to do with it, so it is in nobody's way.
		}
		++rays;
		if (!seen(*look, person, c.object, *c.data, c.focus)) {
			continue;
		}
		auto lines = lines_of(person, c.object, *c.data).lines;
		// What only says why not stands back for something that can be done, unless it is clearly the nearer.
		const double score = c.score + (std::ranges::any_of(lines, [](const auto& line) { return line.why.empty(); }) ? 0 : blocked);
		if (lines.empty() || score >= best) {
			continue;
		}
		best = score;
		chosen = &c;
		its = std::move(lines);
	}
	if (chosen) {
		set_target(chosen->object, chosen->focus, std::move(its));
	}
	before_ = offer_.target;
}

bool InteractionChooser::usable(EntityId person, EntityId object, const assets::ObjectData& data) const
{
	return std::ranges::any_of(data.actions, [&](const auto& action) { return things_.may(person, object, action.id); });
}

InteractionChooser::Lines InteractionChooser::lines_of(EntityId person, EntityId object, const assets::ObjectData& data)
{
	Lines out;
	for (const auto& action : data.actions) {
		if (out.lines.size() == choice_lines) {
			break;
		}
		if (const auto known = std::ranges::find_if(room_, [&](const Room& n) { return n.object == object && n.action == action.id; });
			known != room_.end() && (!known->why.empty() || things_.may(person, object, action.id))) {
			out.lines.push_back({action.id, action.text, known->why, false, object});
			continue;
		}
		const auto answer = things_.can(person, object, action.id);
		using enum InteractionRefusal;
		if (action.kind == Kind::Put && (answer || answer.refusal == NoRoom)) {
			room_.push_back({object, action.id, answer.text, ticks_});
		}
		if (answer.refusal == TooFar) {
			out.too_far = answer.text;
		} else if (answer.refusal != Unavailable && answer.refusal != Busy) {
			out.lines.push_back({action.id, action.text, answer.text, false, object});
		}
	}
	return out;
}

std::vector<EntityId> InteractionChooser::in_hand(EntityId person) const
{
	std::vector<EntityId> out;
	const auto holding = things_.actor(person).holding;
	std::ranges::copy_if(holding, std::back_inserter(out), [](EntityId id) { return id != 0; });
	if (out.size() == 2 && things_.held(out[1])->serial > things_.held(out[0])->serial) {
		std::swap(out[0], out[1]);
	}
	return out;
}

// What lies in an open drawer hides its handle, and the other way round: each has the other's lines after its own, so that both can
// be had from one place.
void InteractionChooser::add_neighbours(EntityId person)
{
	const auto shuts = [&](EntityId object, std::string_view name) {
		const auto data = things_.data(object);
		const auto* place = data ? data->place(name) : nullptr;
		return place && !place->when.empty();
	};
	std::vector<EntityId> others;
	if (const auto in = offer_.target ? things_.lies_in(offer_.target) : std::nullopt; in && shuts(in->object, in->place)) {
		others.push_back(in->object);
	}
	const auto own = offer_.target ? things_.data(offer_.target) : nullptr;
	if (own && std::ranges::any_of(own->places, [](const auto& place) { return !place.when.empty(); })) {
		std::vector<EntityId> waiting{offer_.target};
		for (std::size_t i = 0; i < waiting.size(); ++i) {
			if (const auto in = i ? things_.lies_in(waiting[i]) : std::nullopt; in && in->object == offer_.target && shuts(in->object, in->place)) {
				others.push_back(waiting[i]);
			}
			if (const auto* children = scene_.children_of(waiting[i])) {
				waiting.insert(waiting.end(), children->begin(), children->end());
			}
		}
	}
	for (const EntityId other : others) {
		const auto data = things_.data(other);
		if (!data) {
			continue;
		}
		for (auto& line : lines_of(person, other, *data).lines) {
			if (offer_.lines.size() < choice_lines && line.why.empty()) {
				offer_.lines.push_back(std::move(line));
			}
		}
	}
}

void InteractionChooser::add_held(EntityId person)
{
	const auto doing = things_.actor(person);
	if (doing.hands.object || (doing.body.object && doing.body.step != Step::Loop)) {
		return;
	}
	bool told = false;
	for (const EntityId id : in_hand(person)) {
		if (offer_.lines.size() >= choice_lines) {
			return;
		}
		for (auto& line : lines_of(person, id, *things_.data(id)).lines) {
			if (offer_.lines.size() < choice_lines) {
				line.puts_down = !told && things_.data(id)->action(line.action)->kind == Kind::Put;
				told = told || line.puts_down;
				offer_.lines.push_back(std::move(line));
			}
		}
	}
}

bool InteractionChooser::put_down(EntityId person)
{
	const auto held = in_hand(person);
	for (const EntityId id : held) {
		const auto data = things_.data(id);
		const auto put = std::ranges::find(data->actions, Kind::Put, &assets::ObjectAction::kind);
		if (put != data->actions.end()) {
			begin(person, id, put->id);
			return true;
		}
	}
	return false;
}

void InteractionChooser::set_target(EntityId object, PVec3 focus, std::vector<InteractionLine> lines)
{
	offer_.target = object;
	offer_.key = scene_.view(object)->get<InteractComponent>()->key;
	offer_.focus = focus;
	offer_.lines = std::move(lines);
	std::vector<EntityId> waiting{object};
	for (std::size_t i = 0; i < waiting.size(); ++i) {
		if (i && scene_.view(waiting[i])->get<InteractComponent>()) {
			continue;
		}
		shown_.insert(waiting[i]);
		if (const auto* children = scene_.children_of(waiting[i])) {
			waiting.insert(waiting.end(), children->begin(), children->end());
		}
	}
}

// What was tapped is the target whatever is nearer, until the person has turned to something else.
bool InteractionChooser::keep_picked(EntityId person, const CharacterStatus& status)
{
	const auto data = things_.data(picked_->object);
	const auto focus = data && scene_.contains(picked_->object) ? focus_of(picked_->object, *data) : std::nullopt;
	if (!focus || lately_.empty() || ticks_ - picked_->tick > tap_keeps) {
		return false;
	}
	const auto* camera = &lately_.front();
	const double away = std::hypot(double(focus->x - status.place.feet.x), double(focus->z - status.place.feet.z));
	picked_->nearest = std::min(picked_->nearest, away);
	if (ticks_ - picked_->tick > tap_settles && away > picked_->nearest + tap_walk) {
		return false;
	}
	const double x = double(focus->x) - double(camera->at.x), y = double(focus->y) - double(camera->at.y), z = double(focus->z) - double(camera->at.z);
	if (-(x * camera->back[0] + y * camera->back[1] + z * camera->back[2]) < 0.5 * std::sqrt(x * x + y * y + z * z)) {
		return false; // More than 60 degrees off the middle of the picture.
	}
	if (const auto moved = things_.parts_moved(picked_->object); picked_->asked != ticks_ && (away <= choice_reach || moved != picked_->moved || ticks_ - picked_->asked >= tap_asks)) {
		picked_->lines = lines_of(person, picked_->object, *data).lines;
		picked_->asked = ticks_;
		picked_->moved = moved;
	}
	if (picked_->lines.empty()) {
		return false;
	}
	set_target(picked_->object, *focus, picked_->lines);
	before_ = offer_.target;
	return true;
}

std::optional<InteractionChooser::Lens> InteractionChooser::lens(EntityId person) const
{
	const auto own = game_.player() == person ? game_.player_view() : std::nullopt;
	const EntityId camera = own ? game_.camera() : game_.third_person_camera_entity();
	const auto world = scene_.world_transform(camera);
	const auto view = scene_.view(camera);
	const auto* component = view ? view->get<CameraComponent>() : nullptr;
	if (!world || !component) {
		return std::nullopt;
	}
	const auto& m = world->matrix;
	Lens out;
	out.at = {float(m[12]), float(m[13]), float(m[14])};
	out.half = std::tan(component->vertical_fov_degrees * std::numbers::pi / 360);
	if (own) { // Where the last frame left the camera's turn is not the tick's.
		const double sy = std::sin(own->yaw), cy = std::cos(own->yaw), sp = std::sin(own->pitch), cp = std::cos(own->pitch);
		out.right = {cy, 0, -sy};
		out.up = {sy * sp, cp, cy * sp};
		out.back = {sy * cp, -sp, cy * cp};
		return out;
	}
	const auto axis = [&](std::size_t from) {
		const double l = std::max(std::sqrt(m[from] * m[from] + m[from + 1] * m[from + 1] + m[from + 2] * m[from + 2]), 1e-12);
		return std::array{m[from] / l, m[from + 1] / l, m[from + 2] / l};
	};
	out.right = axis(0);
	out.up = axis(4);
	out.back = axis(8);
	return out;
}

EntityId InteractionChooser::tapped(EntityId person, const ScreenPoint& tap)
{
	if (lately_.empty()) {
		return 0;
	}
	// The host's ticks are a sixtieth of a second.
	const auto* camera = &lately_[std::min(std::size_t(std::clamp(tap.ago, 0.0, 1.0) * 60 + 0.5), lately_.size() - 1)];
	const auto along = [&](std::size_t i) { return (camera->right[i] * tap.right + camera->up[i] * tap.up) * camera->half - camera->back[i]; };
	const double x = along(0), y = along(1), z = along(2), length = std::sqrt(x * x + y * y + z * z);
	physics::RaycastFilter others;
	others.ignore = person;
	if (const auto hit = physics_.raycast(camera->at, {float(x / length), float(y / length), float(z / length)}, tap_far, others)) {
		// The nearest thing up from what was hit; what lies in a drawer is not the drawer.
		for (std::optional<EntityId> at = hit->entity; at && *at; at = scene_.parent_of(*at)) {
			if (const auto view = scene_.view(*at); !view || !view->get<InteractComponent>()) {
				continue;
			}
			if (const auto data = things_.data(*at); data && !data->character && usable(person, *at, *data)) {
				return *at;
			}
			break;
		}
	}
	// Beside it, or a thing with nothing to hit, such as a table's edge.
	struct Near {
		double off = 0;
		EntityId object = 0;
		PVec3 focus;
		std::shared_ptr<const assets::ObjectData> data;
	};
	std::vector<Near> near_it;
	for (const EntityId id : things_.objects()) {
		auto data = things_.data(id);
		const auto focus = data && usable(person, id, *data) ? focus_of(id, *data) : std::nullopt;
		if (!focus) {
			continue;
		}
		const std::array way{double(focus->x) - double(camera->at.x), double(focus->y) - double(camera->at.y), double(focus->z) - double(camera->at.z)};
		const auto part = [&](const std::array<double, 3>& axis) { return way[0] * axis[0] + way[1] * axis[1] + way[2] * axis[2]; };
		const double depth = -part(camera->back) * camera->half;
		if (depth < 0.05 || -part(camera->back) > double(tap_far)) {
			continue;
		}
		const double off = std::hypot(part(camera->right) / depth - tap.right, part(camera->up) / depth - tap.up);
		if (off <= tap_width) {
			near_it.push_back({off, id, *focus, std::move(data)});
		}
	}
	std::ranges::sort(near_it, [](const Near& a, const Near& b) { return a.off != b.off ? a.off < b.off : a.object < b.object; });
	Eyes from;
	from.at = camera->at;
	for (std::size_t i = 0; i < near_it.size() && i < choice_rays; ++i) {
		if (seen(from, person, near_it[i].object, *near_it[i].data, near_it[i].focus)) {
			return near_it[i].object;
		}
	}
	return 0;
}

void InteractionChooser::do_tap(EntityId person, const ScreenPoint& tap)
{
	const auto doing = things_.actor(person).body;
	if ((doing.object && doing.step != Step::Loop) || offer_.page) {
		return; // One thing at a time; the way out has its button.
	}
	if (pressed_ && ticks_ - pressed_ <= choice_haste) {
		return; // The second of a double tap, on a button that has gone.
	}
	picked_.reset();
	const EntityId object = tapped(person, tap);
	const auto data = object ? things_.data(object) : nullptr;
	if (!data) {
		return;
	}
	auto found = lines_of(person, object, *data);
	if (found.lines.empty()) {
		if (!found.too_far.empty()) {
			game_.announce(found.too_far);
		}
		return;
	}
	if (found.lines.size() == 1 && found.lines.front().why.empty()) {
		begin(person, object, found.lines.front().action);
		return;
	}
	if (std::ranges::none_of(found.lines, [](const auto& line) { return line.why.empty(); })) {
		game_.announce(found.lines.front().why);
	}
	picked_ = Picked{object, std::numeric_limits<double>::max(), ticks_, std::move(found.lines), ticks_, things_.parts_moved(object)};
}

void InteractionChooser::do_line(EntityId person, const TouchedLine& line)
{
	if (offer_.page) {
		if (line.action.empty()) {
			end(person); // A button of its own: no double press of what began it.
		} else if (line.action == next_page_line || line.action == page_back_line) {
			turn(person, line.action == next_page_line ? 1 : -1);
		}
		return;
	}
	if (just_shut()) {
		return; // "Stop reading" has become "Stand up" under the finger.
	}
	if (line.action.empty()) {
		if (!offer_.way_out.empty()) {
			end(person); // A button of its own: no double press of what began it.
		}
		return;
	}
	EntityId object = line.object ? line.object : offer_.target;
	if (!line.object) { // An input file names only the action: a line there is, of the target or of what is held.
		if (const auto shown = std::ranges::find(offer_.lines, line.action, &InteractionLine::action); shown != offer_.lines.end()) {
			object = shown->object;
		}
	}
	if (began_ && ticks_ - began_ <= choice_haste) {
		return; // The second finger of a hasty hand.
	}
	if (object) {
		begin(person, object, line.action);
	} else {
		game_.announce("There is nothing to use here"); // Only an input file can ask for that.
	}
}

void InteractionChooser::begin(EntityId person, EntityId object, const std::string& action)
{
	const auto answer = things_.use(person, object, action);
	if (answer) {
		began_ = pressed_ = ticks_;
		marked_.reset();
		picked_.reset();
	} else {
		// What is known of the room for it is older than this answer.
		std::erase_if(room_, [&](const Room& n) { return n.object == object && n.action == action; });
		game_.announce(answer.text);
	}
}

void InteractionChooser::end(EntityId person)
{
	const auto stays = [&] {
		const auto hands = things_.actor(person).hands;
		return hands.object && hands.step != Step::Leave && !hands.leaving;
	};
	const bool stayed = stays();
	(void)things_.leave(person);
	pressed_ = ticks_;
	if (stayed && !stays()) {
		shut_ = ticks_; // Also before the page was there.
	}
	marked_.reset();
}

void InteractionChooser::ways_out(EntityId person)
{
	const auto now = things_.actor(person);
	const auto action_of = [&](const InteractionActivity& a) -> const assets::ObjectAction* {
		const auto data = things_.data(a.object);
		return data ? data->action(a.action) : nullptr; // The things keep the data.
	};
	const auto* hands = now.hands.object ? action_of(now.hands) : nullptr;
	const bool holds_on = hands && hands->kind == Kind::Stay && now.hands.step != Step::Leave;
	if (now.body.object && now.body.step != Step::Loop) {
		const auto* action = action_of(now.body);
		const bool stay = action && action->kind == Kind::Stay;
		if (now.body.step == Step::Approach || now.body.step == Step::Align) {
			offer_.way_out = "Stop";
		} else if (stay) {
			(now.body.step == Step::Leave || now.body.leaving ? offer_.doing : offer_.way_out) = now.body.step == Step::Leave || now.body.leaving ? "Getting up" : "Get up again";
		} else if (now.body.leaving) {
			offer_.doing = "Stopping";
		} else if (!now.body.then.empty() || (now.body.step == Step::Enter && !now.body.changed)) {
			offer_.way_out = "Stop";
		} else {
			offer_.doing = action ? action->text : "";
		}
	} else if (holds_on && (!now.body.object || now.hands.request > now.body.request)) {
		offer_.way_out = hands->read ? "Stop reading" : "Stop"; // The newest first, as leave() has it.
	} else if (now.body.object) {
		offer_.way_out = now.posture == "sitting" ? "Stand up" : now.posture == "standing" ? "Stop" : "Get up";
	}
}

bool InteractionChooser::read_on(EntityId person)
{
	auto page = things_.reading(person);
	if (!page) {
		return false;
	}
	offer_ = {};
	shown_.clear();
	picked_.reset();
	marked_.reset();
	const bool first = page->number == 1, last = page->number == page->count;
	if (page->count > 1) {
		offer_.lines.push_back({std::string(next_page_line), "Next page", last ? "This is the last page" : "", !last, page->object});
		offer_.lines.push_back({std::string(page_back_line), "Page back", first ? "This is the first page" : "", false, page->object});
	}
	offer_.way_out = "Stop reading";
	offer_.way_out_marked = last;
	offer_.page = std::move(page);
	return true;
}

// The second of two presses in haste was for beginning to read: nobody has seen this page yet.
void InteractionChooser::turn(EntityId person, int by)
{
	if (began_ && ticks_ - began_ <= choice_haste) {
		return;
	}
	if (!things_.turn_page(person, by)) {
		game_.announce(by > 0 ? "This is the last page" : "This is the first page");
	}
}

bool InteractionChooser::just_shut() const { return shut_ && ticks_ - shut_ <= choice_haste; }

void InteractionChooser::shut(EntityId person)
{
	if (began_ && ticks_ - began_ <= choice_haste) {
		return;
	}
	end(person);
}

void InteractionChooser::mark()
{
	if (marked_ && marked_->target != offer_.target) {
		marked_.reset();
	}
	const auto can = [](const InteractionLine& line) { return line.why.empty(); };
	if (marked_) {
		if (marked_->action.empty() && !offer_.way_out.empty()) {
			offer_.way_out_marked = true;
			return;
		}
		if (const auto line = std::ranges::find_if(offer_.lines, [&](const auto& l) { return l.object == marked_->object && l.action == marked_->action; }); line != offer_.lines.end() && can(*line)) {
			line->marked = true;
			return;
		}
	}
	// What is in the hand comes last by itself: a press before a chair, or on it, is not for dropping what one carries.
	const auto of_target = [&](const InteractionLine& line) { return can(line) && line.object == offer_.target; };
	if (const auto line = std::ranges::find_if(offer_.lines, of_target); line != offer_.lines.end()) {
		line->marked = true;
	} else if (!offer_.way_out.empty()) {
		offer_.way_out_marked = true;
	} else if (const auto held = std::ranges::find_if(offer_.lines, can); held != offer_.lines.end()) {
		held->marked = true;
	}
	// With nothing but grey lines none is marked: the press only says why not.
}

bool InteractionChooser::next()
{
	std::vector<Mark> all; // What the mark can be on, in the order shown.
	std::size_t at = 0;
	for (auto& line : offer_.lines) {
		if (line.why.empty()) {
			if (line.marked) {
				at = all.size();
			}
			all.push_back({offer_.target, line.object, line.action});
		}
	}
	if (!offer_.way_out.empty()) {
		if (offer_.way_out_marked) {
			at = all.size();
		}
		all.push_back({offer_.target, offer_.target, {}});
	}
	if (all.size() < 2) {
		return false;
	}
	marked_ = all[(at + 1) % all.size()];
	offer_.way_out_marked = false;
	for (auto& line : offer_.lines) {
		line.marked = false;
	}
	mark();
	return true;
}

void InteractionChooser::act(EntityId person)
{
	if (const auto line = std::ranges::find(offer_.lines, true, &InteractionLine::marked); line != offer_.lines.end()) {
		begin(person, line->object, line->action);
	} else if (offer_.way_out_marked) {
		if (!began_ || ticks_ - began_ > choice_haste) {
			end(person);
		}
	} else if (!offer_.lines.empty()) {
		game_.announce(offer_.lines.front().why);
	}
}

} // namespace engine::gameplay
