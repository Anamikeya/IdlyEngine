#pragma once

// Reads a stopped script's state for ScriptDebugger, raw. Everything runs under engine_lua_look: nothing is made in the state,
// nothing of the script's is called and no error gets out onto the stopped stack.

#include "engine/scripting/debug_values.h"
#include "engine/scripting/script_debug_hook.h"

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace engine::scripting {

class ScriptRuntime;

// The metatables of Vec3, Color, Quat, Entity and Asset, by which their values are known; found once a runtime.
struct EngineTypes {
	std::array<const void*, 5> metatables{};
	bool known = false;
};

// Is it a chunk of the sandbox's own (pcall, xpcall...), and no script's?
[[nodiscard]] inline bool is_sandbox(std::string_view source) { return source == "=sandbox"; }
// As the runtime names scripts: "@/Game/Scripts/Gate" is one's; a text given to load() has only its short name.
[[nodiscard]] std::string script_name(const lua_Debug& at);
// "3" or "3.0", as Lua writes the number at `index`.
[[nodiscard]] std::string number_text(lua_State* L, int index);

class DebugReader {
public:
	DebugReader(const DebugPlace& place, const ScriptRuntime& runtime, EngineTypes& types) : place_(place), runtime_(runtime), types_(types) {}

	[[nodiscard]] Result<DebugStack> stack(std::size_t first, std::size_t count) const;
	[[nodiscard]] Result<DebugPage> children(int frame, std::string_view path, std::size_t first, std::size_t count) const;
	[[nodiscard]] Result<DebugValue> value(int frame, std::string_view path) const;
	[[nodiscard]] std::optional<Value> field(EntityId entity, std::string_view name) const;
	// False with a problem when it cannot be compared.
	[[nodiscard]] bool holds(const DebugCondition& condition, std::string& problem) const;

private:
	DebugPlace place_;
	const ScriptRuntime& runtime_;
	EngineTypes& types_;
};

} // namespace engine::scripting
