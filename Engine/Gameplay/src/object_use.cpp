#include "engine/gameplay/object_use.h"

#include <algorithm>

namespace engine::gameplay {
namespace {

std::string quoted(std::string_view text)
{
	return '\'' + std::string(text) + '\'';
}

std::string values_of(const assets::ObjectState& state)
{
	std::string out;
	for (const std::string& value : state.values) {
		out += (out.empty() ? "" : ", ") + value;
	}
	return out;
}

} // namespace

std::vector<std::string> check_object_use(
	const InteractComponent& interact, const assets::ObjectData& object, const ObjectSurroundings& around)
{
	std::vector<std::string> problems;
	for (const ObjectStateValue& start : interact.states) {
		const assets::ObjectState* state = object.state(start.state);
		if (!state) {
			problems.push_back("it starts with the state " + quoted(start.state) + ", which its object file does not have");
		} else if (!state->has(start.value)) {
			problems.push_back("its state " + quoted(start.state) + " starts as " + quoted(start.value) + "; the values are " + values_of(*state));
		}
	}
	for (const ObjectLink& link : interact.links) {
		const std::string follows = "its state " + quoted(link.state) + " follows " + quoted(link.other) + " of " + quoted(link.key);
		const assets::ObjectState* state = object.state(link.state);
		if (!state) {
			problems.push_back(follows + ", but its object file has no such state");
			continue;
		}
		if (std::ranges::any_of(interact.states, [&](const ObjectStateValue& start) { return start.state == link.state; })) {
			problems.push_back(follows + " and also starts with a value of its own; it can do one of the two");
		}
		const ObjectSurroundings::Other other = around.by_key(link.key);
		if (!other.interact) {
			problems.push_back(follows + ", but no entity has that key");
			continue;
		}
		if (!other.object) {
			continue;
		}
		const assets::ObjectState* followed = other.object->state(link.other);
		if (!followed) {
			problems.push_back(follows + ", which has no such state");
		} else if (!std::ranges::is_permutation(state->values, followed->values)) {
			problems.push_back(follows + ", but the values differ: " + values_of(*state) + " here and " + values_of(*followed) + " there");
		}
	}
	for (const assets::ObjectPart& part : object.parts) {
		if (!around.has_child(part.child)) {
			problems.push_back("its part " + quoted(part.name) + " is the child \"" + part.child + "\", and there is none of that name under it");
		}
	}
	return problems;
}

} // namespace engine::gameplay
