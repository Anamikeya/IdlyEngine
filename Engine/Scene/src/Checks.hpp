#pragma once
// Checks shared by the scene's sources; not part of its interface.
#include <engine/scene/Scene.hpp>
namespace engine::detail {
// What a scene requires of every local transform: an entity's and an instance's.
Result<void> check_transform(const Transform &);
} // namespace engine::detail
