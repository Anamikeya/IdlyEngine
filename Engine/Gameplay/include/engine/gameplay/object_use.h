#pragma once
// Whether what a scene says of one interactive entity (InteractComponent) fits its object file and the entities around it
// (Milestone 14, slice 2a). Nothing here can be told from the file alone, and a scene that fails it still loads: packaging
// refuses it, and a host may show it.

#include <engine/assets/object_file.h>
#include <engine/scene/Scene.hpp>

#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace engine::gameplay {

struct ObjectSurroundings {
	// Whether an entity of this name is under this one. The children of a child that is an interactive object itself are
	// that object's, so they are not looked at.
	std::function<bool(std::string_view name)> has_child;
	// What the entity with this key is: its component and its file. Null components: no such entity. Null file: it names
	// none that can be read, which is a problem of that entity.
	struct Other {
		const InteractComponent* interact = nullptr;
		const assets::ObjectData* object = nullptr;
	};
	std::function<Other(std::string_view key)> by_key;
};

// One text for each thing wrong, in the order of the record and then of the file's parts.
[[nodiscard]] std::vector<std::string> check_object_use(
	const InteractComponent& interact, const assets::ObjectData& object, const ObjectSurroundings& around);

} // namespace engine::gameplay
