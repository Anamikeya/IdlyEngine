#pragma once
// The guide over MCP (Milestone 14, slice T3): what the tool `guide` answers. An assistant asks for a topic, a word, a Lua function or a
// tool and gets a short text with an example. All of it is text built into the program: docs/guide/topics.md, docs/guide/functions.txt,
// docs/guide/calls.txt, and docs/lua/engine.lua, from which the signatures come. No network, no files, no project. The relay answers by
// itself, so it works with no editor open; the editor answers the same (docs/MCP.md, "The guide").
//
// A library of its own (engine::guide), for the relay and the editor: the player does not hold it.
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace engine::remote::guide {

struct Topic {
	std::string name;               // "triggers"
	std::string about;              // Its one line in the list of topics.
	std::vector<std::string> words; // What else people call it.
	std::string text;               // The answer, as docs/guide/topics.md has it: @PLAYER@ and @EDITOR@ not filled in.
};

// A name scripts can use: a table (engine.input), a type (Vec3), a function, a method (Entity:play), a field (Entity.velocity) or an event
// (EngineScript:on_hit).
struct LuaName {
	std::string name;
	std::string signature; // "engine.raycast(origin: Vec3, direction: Vec3, distance?: number, ignore?: Entity): RaycastHit?"
	std::string about;     // Its comment in engine.lua, in one line.
	std::string example;   // One line of Lua; empty for a table of functions.
	bool group = false;    // A table or a type: its answer lists what is in it.
};

[[nodiscard]] std::span<const Topic> topics();
[[nodiscard]] std::span<const LuaName> lua_names();
// The calls that show a tool, one or more, their arguments as JSON text; empty when there is none.
[[nodiscard]] std::span<const std::string> example_calls(std::string_view tool);
// What could not be read in the files above, for the tests: empty.
[[nodiscard]] std::span<const std::string> problems();

// The answer, never empty: with nothing asked the list of topics, and for a word nobody knows the nearest topics. `programs` is the
// folder of engine_player.exe and engine_editor.exe, for the commands in it; empty: they are looked for on PATH.
[[nodiscard]] std::string answer(std::string_view about, const std::filesystem::path& programs);

} // namespace engine::remote::guide
