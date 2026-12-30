#pragma once
// The MCP bridge's tools (Milestone 10, slices 2 and 3): one table that the relay lists and the editor runs, so both
// always agree on the names, descriptions and input schemas. docs/MCP.md describes each tool.
#include <engine/core/Result.hpp>
#include <engine/remote/json.h>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace engine::remote {

struct ToolSpec {
    std::string_view name;
    std::string_view group;       // Guide, Editor, Scene, Assets, Scripts, Play, Debugger, View: how docs/MCP.md groups them.
    std::string_view description; // What a model reads to choose the tool.
    std::string_view input_schema; // JSON Schema text: an object with "properties", "required" and no other members.
    bool changes = false;          // Changes the scene, a file or the play state; read-only otherwise.
    bool ready = false;            // Runs in this build; the others answer that they are not there yet.
    bool waits = false;            // Changes nothing, but holds the editor still for a while: waits for a busy user as a change does.
};

// Every tool, in the order tools/list gives them.
std::span<const ToolSpec> tool_table();
const ToolSpec *find_tool(std::string_view name);

// tools/list's result: {"tools": [{name, description, inputSchema, annotations}...]}.
Json tool_list();

// Checks a call's arguments against the tool's schema: an object (or none), only the properties it names, each of the
// type it says (and in its enum and range), and the required ones present. The error names the argument and the rule.
Result<void> check_arguments(const ToolSpec &, const Json &arguments);

// What a tool call returns: text and images, and whether it failed. MCP's CallToolResult.
struct ToolContent {
    enum class Kind : std::uint8_t { Text, Image };
    Kind kind = Kind::Text;
    std::string text;      // Text.
    std::string data;      // Image: base64.
    std::string mime_type; // Image: "image/png".
};
struct ToolResult {
    std::vector<ToolContent> content;
    bool is_error = false;
    static ToolResult text(std::string text);
    static ToolResult error(std::string text);
    // Compact JSON as the text.
    static ToolResult json(const Json &value);
    Json to_json() const;
};

// RFC 4648 base64 with padding, for image content.
std::string base64(std::span<const std::uint8_t> bytes);

} // namespace engine::remote
