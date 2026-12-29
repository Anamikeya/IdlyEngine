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
constexpr float standing_eyes = 1.55f; // m above the feet; in a posture as high as its camera.
constexpr double beside = 0.9;         // m: what is so near is within reach behind the back too.
constexpr double ahead_at_least = 0.2; // The cosine of how far to the side one may be that is not.
constexpr double blocked = 0.4;        // Added to the score of a thing nothing can be done with just now.
constexpr float hips = 0.9f;            // m above the floor.
constexpr float into = 0.10f;          // m a focus may lie inside something: a switch in its wall.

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
	Taken taken;
	const EntityId person = game_.controlled();
	if (suspended() || !person || game_.phase() != GamePhase::Playing || !game_.character_status(person)) {
		offer_ = {};
		shown_.clear();
		before_ = 0;
		marked_.reset();
		return taken;
	}
	const auto look = [&] {
		choose(person);
		ways_out(person);
		mark();
	};
	look();
	if (input.went_down(interact_next_action).value_or(false)) {
		taken.next = next();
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

// How the person looks. A look between two ticks is in the scene only once the host has drawn a frame, so in first person it is
// asked of the game.
std::optional<InteractionChooser::Eyes> InteractionChooser::eyes(EntityId person, const CharacterStatus& status) const
{
	Eyes out;
	out.at = status.place.feet;
	out.at.y += standing_eyes;
	if (const auto data = things_.data(person); data && data->character) {
		const auto& postures = data->character->postures;
		const auto now = std::ranges::find(postures, things_.actor(person).posture, &assets::ObjectCharacter::Posture::name);
		if (now != postures.end() && now->camera > 0) {
			out.at.y = status.place.feet.y + float(now->camera);
		}
	}
	if (const auto view = game_.player_view(); view && game_.player() == person) {
		out.yaw = view->yaw;
		out.pitch = view->pitch;
		out.first_person = true;
		return out;
	}
	double x = std::sin(status.place.facing), z = std::cos(status.place.facing); // Which way the body faces.
	if (const auto camera = scene_.world_transform(game_.third_person_camera_entity())) {
		const auto& m = camera->matrix;
		out.pitch = std::asin(std::clamp(-m[9], -1.0, 1.0));
		if (const double l = std::hypot(m[8], m[10]); l > 1e-6) {
			const double cx = -m[8] / l, cz = -m[10] / l;
			// Halfway while they agree; the further they part the more it is the camera's, and from a right angle on it alone: who
			// stands with their back to a thing and looks round at it means that thing.
			const double body = std::max(0.0, cx * x + cz * z);
			x = cx + body * x;
			z = cz + body * z;
		}
	}
	out.yaw = std::atan2(-x, -z);
	return out;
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
	// What one sits on is not in one's own way.
	const EntityId seat = things_.actor(person).body.object;
	physics::RaycastFilter others;
	others.ignore = person;
	others.beside = {&seat, seat ? std::size_t(1) : std::size_t(0)};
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
	const auto look = eyes(person, *status);
	if (!look || (doing.body.object && doing.body.step != Step::Loop)) {
		return; // The target is kept in mind meanwhile.
	}
	struct Candidate {
		double score = 0;
		EntityId object = 0;
		PVec3 focus;
		std::shared_ptr<const assets::ObjectData> data;
	};
	std::vector<Candidate> found;
	for (const EntityId id : things_.objects()) {
		auto data = things_.data(id);
		if (!data || data->actions.empty()) {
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
	for (const Candidate& c : found) {
		if (rays == choice_rays || c.score >= best) {
			break;
		}
		if (std::ranges::none_of(c.data->actions, [&](const auto& action) { return things_.may(person, c.object, action.id); })) {
			continue; // Nothing to do with it, so it is in nobody's way.
		}
		++rays;
		if (!seen(*look, person, c.object, *c.data, c.focus)) {
			continue;
		}
		std::vector<InteractionLine> lines;
		for (const auto& action : c.data->actions) {
			if (lines.size() == choice_lines) {
				break;
			}
			const auto answer = things_.can(person, c.object, action.id);
			using enum InteractionRefusal;
			if (answer.refusal != Unavailable && answer.refusal != Busy && answer.refusal != TooFar) {
				lines.push_back({action.id, action.text, answer.text, false});
			}
		}
		// What only says why not stands back for something that can be done, unless it is clearly the nearer.
		const double score = c.score + (std::ranges::any_of(lines, [](const auto& line) { return line.why.empty(); }) ? 0 : blocked);
		if (lines.empty() || score >= best) {
			continue;
		}
		best = score;
		offer_.target = c.object;
		offer_.focus = c.focus;
		offer_.lines = std::move(lines);
	}
	if (offer_.target) {
		offer_.key = scene_.view(offer_.target)->get<InteractComponent>()->key;
		std::vector<EntityId> waiting{offer_.target};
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
	before_ = offer_.target;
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

void InteractionChooser::mark()
{
	if (marked_ && marked_->object != offer_.target) {
		marked_.reset();
	}
	const auto can = [](const InteractionLine& line) { return line.why.empty(); };
	if (marked_) {
		if (marked_->action.empty() && !offer_.way_out.empty()) {
			offer_.way_out_marked = true;
			return;
		}
		if (const auto line = std::ranges::find(offer_.lines, marked_->action, &InteractionLine::action); line != offer_.lines.end() && can(*line)) {
			line->marked = true;
			return;
		}
	}
	if (const auto line = std::ranges::find_if(offer_.lines, can); line != offer_.lines.end()) {
		line->marked = true;
	} else if (!offer_.way_out.empty()) {
		offer_.way_out_marked = true;
	}
	// With nothing but grey lines none is marked: the press only says why not.
}

bool InteractionChooser::next()
{
	std::vector<std::string> all; // What the mark can be on, in the order shown.
	std::size_t at = 0;
	for (auto& line : offer_.lines) {
		if (line.why.empty()) {
			if (line.marked) {
				at = all.size();
			}
			all.push_back(line.action);
		}
	}
	if (!offer_.way_out.empty()) {
		if (offer_.way_out_marked) {
			at = all.size();
		}
		all.emplace_back();
	}
	if (all.size() < 2) {
		return false;
	}
	marked_ = Mark{offer_.target, all[(at + 1) % all.size()]};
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
		const auto answer = things_.use(person, offer_.target, line->action);
		if (answer) {
			began_ = pressed_ = ticks_;
			marked_.reset();
		} else {
			game_.announce(answer.text);
		}
	} else if (offer_.way_out_marked) {
		if (!began_ || ticks_ - began_ > choice_haste) {
			(void)things_.leave(person);
			pressed_ = ticks_;
			marked_.reset();
		}
	} else if (!offer_.lines.empty()) {
		game_.announce(offer_.lines.front().why);
	}
}

} // namespace engine::gameplay
