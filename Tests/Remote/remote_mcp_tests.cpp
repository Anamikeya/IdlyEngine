// Engine/Remote for the MCP bridge (Milestone 10, slice 2): the JSON reader, JSON-RPC framing, the tool table and its
// argument checks, the pipe and the discovery files, and engine_mcp.exe run as a child over pipes with no window.
#include "engine/test/test.h"

#include "child_process.h"

#include <engine/remote/json.h>
#include <engine/remote/jsonrpc.h>
#include <engine/remote/pipe.h>
#include <engine/remote/tools.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <thread>
#include <variant>
#include <vector>

using namespace engine;
using namespace engine::remote;

namespace {

Json parsed(std::string_view text)
{
	auto result = parse_json(text);
	ENGINE_REQUIRE(result);
	return result.value();
}

// The reader's refusal of `text`, which must be one.
std::string refusal(std::string_view text, const JsonLimits& limits = {})
{
	auto result = parse_json(text, limits);
	ENGINE_REQUIRE(!result);
	ENGINE_CHECK(result.error().code == ErrorCode::ParseError);
	return result.error().message;
}

bool mentions(const std::string& text, std::string_view part) { return text.find(part) != std::string::npos; }

// One folder of its own per test case: CTest runs cases as parallel processes.
std::filesystem::path scratch(const std::string& name)
{
	const auto folder = std::filesystem::temp_directory_path() / ("remote_tests_" + name + "_" + std::to_string(current_process_id()));
	std::filesystem::remove_all(folder);
	std::filesystem::create_directories(folder);
	return folder;
}

const std::filesystem::path relay = std::filesystem::path(ENGINE_MCP_EXE);

// Every line of the relay's stdout is one JSON-RPC response; they are returned in order.
std::vector<rpc::Message> responses(const std::string& out)
{
	std::vector<rpc::Message> list;
	for (const auto& line : test::lines_of(out)) {
		auto read = rpc::read_message(line);
		ENGINE_REQUIRE(std::holds_alternative<rpc::Message>(read));
		const auto& message = std::get<rpc::Message>(read);
		ENGINE_CHECK(message.is_response());
		list.push_back(message);
	}
	ENGINE_CHECK(out.empty() || out.back() == '\n');
	return list;
}

std::string lines(std::initializer_list<std::string_view> messages)
{
	std::string text;
	for (const auto m : messages) text += std::string(m) + "\n";
	return text;
}

// The text of a tool result's first content item.
std::string result_text(const Json& result)
{
	const Json* content = result.find("content");
	ENGINE_REQUIRE(content && content->size() >= 1);
	return (*content)[0].find("text")->as_string();
}

} // namespace

// ---- The reader ----

ENGINE_TEST(json_reader_reads_every_kind_of_value)
{
	const auto value = parsed(" {\"a\": [1, -2.5, 3e2, true, false, null], \"b\": {\"c\": \"d\"}, \"e\": \"\\u00e9\\ud83d\\ude00\\n\\\"\\/\"}\r\n");
	ENGINE_REQUIRE(value.is_object());
	ENGINE_CHECK_EQ(value.size(), std::size_t(3));
	ENGINE_CHECK_EQ(value.key(0), std::string("a"));
	const Json& a = *value.find("a");
	ENGINE_CHECK_EQ(a.size(), std::size_t(6));
	ENGINE_CHECK(a[0].as_integer() == std::int64_t(1));
	ENGINE_CHECK_EQ(a[1].as_number(), -2.5);
	ENGINE_CHECK_EQ(a[2].as_number(), 300.0);
	ENGINE_CHECK(a[3].as_bool() && a[4].is_bool() && !a[4].as_bool() && a[5].is_null());
	ENGINE_CHECK_EQ(value.find("b")->find("c")->as_string(), std::string("d"));
	ENGINE_CHECK_EQ(value.find("e")->as_string(), std::string("\xC3\xA9\xF0\x9F\x98\x80\n\"/"));
	ENGINE_CHECK(value.find("missing") == nullptr);
	ENGINE_CHECK(!a[1].as_integer().has_value());
}

ENGINE_TEST(json_round_trips_through_text)
{
	// Compact text reads and writes back to the same bytes.
	for (const std::string_view text : {"{\"z\":1,\"a\":[true,null,\"x\"],\"m\":{}}", "[]", "\"\\u0001\\\\\"", "-0.5", "1e+21", "[1.5,-3,0.1]",
			 "9007199254740993", "-9223372036854775808", "{\"k\":{\"k\":{\"k\":[[[]]]}}}"})
		ENGINE_CHECK_EQ(to_json(parsed(text)), std::string(text));
	// Values made in code read back equal.
	Json made = Json::object({{"id", std::int64_t(9007199254740993)}, {"name", "caf\xC3\xA9"}, {"list", Json::array({1, 2.25, false, Json()})}});
	made.set("nested", Json::object({{"x", -1}}));
	ENGINE_CHECK(parsed(to_json(made)) == made);
	// A JSON-RPC id beyond a double's exact integers is kept exactly.
	ENGINE_CHECK(parsed("9007199254740993").as_integer() == std::int64_t(9007199254740993));
	// set() replaces in place; push() makes an array.
	Json o = Json::object({{"a", 1}, {"b", 2}});
	o.set("a", 3);
	ENGINE_CHECK_EQ(to_json(o), std::string("{\"a\":3,\"b\":2}"));
	Json list;
	list.push(1).push("two");
	ENGINE_CHECK_EQ(to_json(list), std::string("[1,\"two\"]"));
}

// Milestone 12, fix F3: an entity id of 2^63 or more (ids are unsigned 64-bit) was refused, "\"id\" must be an
// integer", and written back as a rounded double. Whole numbers up to 2^64 - 1 are now read and written exactly.
ENGINE_TEST(json_keeps_unsigned_64_bit_integers_exactly)
{
	for (const std::string_view text : {"9223372036854775807", "9223372036854775808", "18446744073709551614", "18446744073709551615",
			 "[18446744073709551615,-1,0]", "{\"id\":9223372036854775809}"})
		ENGINE_CHECK_EQ(to_json(parsed(text)), std::string(text));
	const Json top = parsed("18446744073709551615");
	ENGINE_CHECK(top.as_unsigned() == std::uint64_t(18446744073709551615ull));
	ENGINE_CHECK(!top.as_integer().has_value()); // Past int64: as before.
	ENGINE_CHECK(parsed("9223372036854775808").as_unsigned() == (std::uint64_t(1) << 63));
	ENGINE_CHECK(parsed("7").as_unsigned() == std::uint64_t(7));
	ENGINE_CHECK(parsed("0").as_unsigned() == std::uint64_t(0));
	ENGINE_CHECK(parsed("4.0e0").as_unsigned() == std::uint64_t(4)); // A whole number however written.
	// Not unsigned 64-bit: negative, fractional, too big, not a number.
	for (const std::string_view text : {"-1", "2.5", "18446744073709551616", "1e300", "\"5\"", "null"})
		ENGINE_CHECK(!parsed(text).as_unsigned().has_value());
	// 2^64 and beyond stay doubles, written as before.
	ENGINE_CHECK_EQ(to_json(parsed("18446744073709551616")), to_json(Json(18446744073709551616.0)));
	ENGINE_CHECK_EQ(to_json(parsed("1e19")), to_json(Json(1e19)));
	// Made in code, compared exactly.
	ENGINE_CHECK_EQ(to_json(Json(std::uint64_t(18446744073709551614ull))), std::string("18446744073709551614"));
	ENGINE_CHECK(Json(std::uint64_t(18446744073709551614ull)) == parsed("18446744073709551614"));
	ENGINE_CHECK(!(Json(std::uint64_t(18446744073709551614ull)) == parsed("18446744073709551615")));
	ENGINE_CHECK(!(parsed("9223372036854775807") == parsed("9223372036854775808")));
	// The tool schemas take them as integers; the bounds still hold.
	ENGINE_CHECK(check_arguments(*find_tool("entity_get"), parsed("{\"id\":18446744073709551614}")));
	ENGINE_CHECK(check_arguments(*find_tool("entity_delete"), parsed("{\"ids\":[9223372036854775808,1]}")));
	ENGINE_CHECK(!check_arguments(*find_tool("entity_get"), parsed("{\"id\":18446744073709551616.5}")));
	ENGINE_CHECK(!check_arguments(*find_tool("entity_get"), parsed("{\"id\":0}")));
}

ENGINE_TEST(json_reader_refuses_what_is_not_exactly_json)
{
	ENGINE_CHECK(mentions(refusal(""), "ends where a value should be"));
	ENGINE_CHECK(mentions(refusal("   "), "ends where a value should be"));
	ENGINE_CHECK(mentions(refusal("[1,]"), "trailing comma"));
	ENGINE_CHECK(mentions(refusal("{\"a\":1,}"), "trailing comma"));
	ENGINE_CHECK(mentions(refusal("[1] x"), "after the value"));
	ENGINE_CHECK(mentions(refusal("{} {}"), "after the value"));
	ENGINE_CHECK(mentions(refusal("// comment\n1"), "unexpected '/'"));
	ENGINE_CHECK(mentions(refusal("[01]"), "leading zero"));
	ENGINE_CHECK(mentions(refusal("[-]"), "digit after '-'"));
	ENGINE_CHECK(mentions(refusal("[1.]"), "digit after '.'"));
	ENGINE_CHECK(mentions(refusal("[1e]"), "exponent"));
	ENGINE_CHECK(mentions(refusal("1e400"), "range of a double"));
	ENGINE_CHECK(mentions(refusal("NaN"), "unexpected"));
	ENGINE_CHECK(mentions(refusal("'single'"), "unexpected"));
	ENGINE_CHECK(mentions(refusal("{a:1}"), "key in quotes"));
	ENGINE_CHECK(mentions(refusal("{\"a\" 1}"), "expected ':'"));
	ENGINE_CHECK(mentions(refusal("{\"a\":1,\"a\":2}"), "appears twice"));
	ENGINE_CHECK(mentions(refusal("\"tab\there\""), "control character"));
	ENGINE_CHECK(mentions(refusal("\"open"), "never ends"));
	ENGINE_CHECK(mentions(refusal("\"\\x\""), "unknown escape"));
	ENGINE_CHECK(mentions(refusal("\"\\u12\""), "four hex digits"));
	ENGINE_CHECK(mentions(refusal("\"\\udc00\""), "lone low surrogate"));
	ENGINE_CHECK(mentions(refusal("\"\\ud800x\""), "without its low surrogate"));
	ENGINE_CHECK(mentions(refusal("\"bad \xFF\""), "not UTF-8"));
	ENGINE_CHECK(mentions(refusal("\"\xC0\xAF\""), "not UTF-8"));
	ENGINE_CHECK(mentions(refusal("\"\xED\xA0\x80\""), "not UTF-8"));
	ENGINE_CHECK(mentions(refusal("tru"), "unexpected"));
	// Where: line and column of the problem.
	ENGINE_CHECK(mentions(refusal("{\n  \"a\": [1,\n    ]\n}"), "line 3, column 5"));
	ENGINE_CHECK(mentions(refusal("[1,2,x]"), "line 1, column 6"));
}

ENGINE_TEST(json_reader_refuses_deep_and_huge_input)
{
	// 64 levels are read; 65 are refused, and so are 100000 (no stack overflow).
	ENGINE_CHECK(parse_json(std::string(64, '[') + std::string(64, ']')));
	ENGINE_CHECK(mentions(refusal(std::string(65, '[') + std::string(65, ']')), "deeper than 64"));
	ENGINE_CHECK(mentions(refusal(std::string(100000, '[')), "deeper than 64"));
	std::string objects;
	for (int i = 0; i < 70; ++i) objects += "{\"a\":";
	ENGINE_CHECK(mentions(refusal(objects + "1" + std::string(70, '}')), "deeper than 64"));
	// The size limit is checked before anything is read.
	ENGINE_CHECK(mentions(refusal(std::string(100, ' ') + "1", {64, 64}), "over the limit of 64"));
	const std::string big = "\"" + std::string((16u << 20), 'x') + "\"";
	ENGINE_CHECK(mentions(refusal(big), "over the limit"));
	// A depth of its own.
	ENGINE_CHECK(mentions(refusal("[[[1]]]", {1024, 2}), "deeper than 2"));
}

// ---- JSON-RPC ----

ENGINE_TEST(jsonrpc_reads_requests_notifications_and_responses)
{
	auto read = rpc::read_message("{\"jsonrpc\":\"2.0\",\"id\":7,\"method\":\"tools/call\",\"params\":{\"name\":\"x\"}}");
	ENGINE_REQUIRE(std::holds_alternative<rpc::Message>(read));
	auto m = std::get<rpc::Message>(read);
	ENGINE_CHECK(m.is_request());
	ENGINE_CHECK(m.id == Json(7));
	ENGINE_CHECK_EQ(m.method, std::string("tools/call"));
	ENGINE_CHECK_EQ(m.params.find("name")->as_string(), std::string("x"));

	read = rpc::read_message("{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}");
	ENGINE_REQUIRE(std::holds_alternative<rpc::Message>(read));
	ENGINE_CHECK(std::get<rpc::Message>(read).is_notification());

	read = rpc::read_message("{\"jsonrpc\":\"2.0\",\"id\":\"a\",\"result\":{}}");
	ENGINE_REQUIRE(std::holds_alternative<rpc::Message>(read));
	ENGINE_CHECK(std::get<rpc::Message>(read).is_response());

	read = rpc::read_message("{\"jsonrpc\":\"2.0\",\"id\":1,\"error\":{\"code\":-32601,\"message\":\"no\"}}");
	ENGINE_REQUIRE(std::holds_alternative<rpc::Message>(read));
	ENGINE_CHECK(std::get<rpc::Message>(read).error.has_value());

	// The builders' text reads back as what they built.
	read = rpc::read_message(rpc::request(Json("r1"), "ping"));
	ENGINE_REQUIRE(std::holds_alternative<rpc::Message>(read));
	ENGINE_CHECK(std::get<rpc::Message>(read).id == Json("r1"));
	ENGINE_CHECK_EQ(rpc::response(Json(3), Json::object()), std::string("{\"jsonrpc\":\"2.0\",\"id\":3,\"result\":{}}"));
	ENGINE_CHECK_EQ(rpc::error_response(Json(), rpc::parse_error, "bad"), std::string("{\"jsonrpc\":\"2.0\",\"id\":null,\"error\":{\"code\":-32700,\"message\":\"bad\"}}"));
	ENGINE_CHECK_EQ(rpc::notification("n"), std::string("{\"jsonrpc\":\"2.0\",\"method\":\"n\"}"));
	// A message never holds a raw newline, so one line is one message.
	ENGINE_CHECK(rpc::response(Json(1), Json("two\nlines")).find('\n') == std::string::npos);
}

ENGINE_TEST(jsonrpc_refuses_broken_messages_with_the_right_codes)
{
	const auto fault = [](std::string_view line) {
		auto read = rpc::read_message(line);
		ENGINE_REQUIRE(std::holds_alternative<rpc::Fault>(read));
		return std::get<rpc::Fault>(read);
	};
	ENGINE_CHECK_EQ(fault("{oops").code, rpc::parse_error);
	ENGINE_CHECK_EQ(fault("[{\"jsonrpc\":\"2.0\",\"method\":\"a\"}]").code, rpc::invalid_request);
	ENGINE_CHECK_EQ(fault("42").code, rpc::invalid_request);
	const auto no_version = fault("{\"id\":5,\"method\":\"ping\"}");
	ENGINE_CHECK_EQ(no_version.code, rpc::invalid_request);
	ENGINE_CHECK(no_version.id == Json(5)); // Answered with its id.
	ENGINE_CHECK_EQ(fault("{\"jsonrpc\":\"1.0\",\"id\":1,\"method\":\"ping\"}").code, rpc::invalid_request);
	ENGINE_CHECK_EQ(fault("{\"jsonrpc\":\"2.0\",\"id\":{},\"method\":\"ping\"}").code, rpc::invalid_request);
	ENGINE_CHECK_EQ(fault("{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"\"}").code, rpc::invalid_request);
	ENGINE_CHECK_EQ(fault("{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"a\",\"params\":\"x\"}").code, rpc::invalid_request);
	ENGINE_CHECK_EQ(fault("{\"jsonrpc\":\"2.0\",\"id\":1}").code, rpc::invalid_request);
	ENGINE_CHECK_EQ(fault("{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":1,\"error\":{\"code\":1,\"message\":\"m\"}}").code, rpc::invalid_request);
	ENGINE_CHECK_EQ(fault("{\"jsonrpc\":\"2.0\",\"id\":1,\"error\":{\"message\":\"m\"}}").code, rpc::invalid_request);
}

ENGINE_TEST(line_reader_splits_a_stream_into_messages)
{
	rpc::LineReader reader(16);
	reader.feed("{\"a\":");
	ENGINE_CHECK(!reader.next().has_value());
	reader.feed("1}\r\n[2]\n\n[3");
	auto line = reader.next();
	ENGINE_REQUIRE(line.has_value());
	ENGINE_CHECK_EQ(line->text, std::string("{\"a\":1}"));
	ENGINE_CHECK_EQ(std::string(reader.next()->text), std::string("[2]"));
	ENGINE_CHECK_EQ(std::string(reader.next()->text), std::string(""));
	ENGINE_CHECK(!reader.next().has_value());
	ENGINE_CHECK_EQ(reader.pending(), std::size_t(2));
	// A line over the limit is dropped as it comes and reported once; the next line is whole.
	reader.feed("]\n" + std::string(10, 'x'));
	reader.feed(std::string(10, 'y'));
	reader.feed(std::string(100, 'z') + "\nok\n");
	ENGINE_CHECK_EQ(std::string(reader.next()->text), std::string("[3]"));
	const auto too_long = reader.next();
	ENGINE_REQUIRE(too_long.has_value());
	ENGINE_CHECK(too_long->too_long);
	ENGINE_CHECK(too_long->text.empty());
	ENGINE_CHECK_EQ(std::string(reader.next()->text), std::string("ok"));
}

// ---- The tool table ----

ENGINE_TEST(tool_table_has_every_tool_of_the_plan_once)
{
	const std::set<std::string> planned{"guide", "editor_status", "log_read", "commands_list", "command_run", "scene_entities", "entity_get", "entity_create",
		"entity_set", "entity_delete", "entity_reparent", "instances_get", "instances_set", "select", "undo", "redo", "scene_open", "scene_save", "assets_list", "asset_info",
		"asset_assign", "material_create", "material_set", "script_read", "script_check", "scripts_check", "script_write", "play", "stop", "pause", "step",
		"game_input", "game_state", "script_profile", "tests_run", "debug_breakpoints", "debug_state", "debug_variables", "debug_continue", "viewport_capture",
		"camera_focus", "interactions_list", "interaction_use", "interaction_set", "interaction_preview"}; // instances_get and instances_set: Milestone 12, slice 2a; script_profile: 13, 1b; scripts_check: 13, 2c; debug_*: 13, 3d; tests_run: 14, T1; guide: 14, T3; interaction*: 14, 5b.
	std::set<std::string> listed, ready;
	for (const auto& tool : tool_table()) {
		ENGINE_CHECK(listed.insert(std::string(tool.name)).second);
		if (tool.ready) ready.insert(std::string(tool.name));
		ENGINE_CHECK(find_tool(tool.name) == &tool);
		ENGINE_CHECK(!tool.description.empty());
	}
	ENGINE_CHECK((listed == planned));
	// Slice 2 ran the read tools, slice 3 the rest: every tool runs now.
	ENGINE_CHECK((ready == planned));
	// The tools that only read say so to the client; the changes are those of the plan.
	const std::set<std::string> reads{"guide", "editor_status", "log_read", "commands_list", "scene_entities", "entity_get", "instances_get", "assets_list", "asset_info",
		"script_read", "script_check", "scripts_check", "game_state", "script_profile", "tests_run", "debug_state", "debug_variables", "viewport_capture", "interactions_list", "interaction_preview"};
	for (const auto& tool : tool_table()) ENGINE_CHECK(tool.changes == !reads.contains(std::string(tool.name)));
	// Only running tests and previewing change nothing and still wait for a busy user, as they hold the editor still.
	for (const auto& tool : tool_table()) ENGINE_CHECK(tool.waits == (tool.name == "tests_run" || tool.name == "interaction_preview"));
	ENGINE_CHECK(find_tool("nope") == nullptr);
}

ENGINE_TEST(every_tool_schema_is_a_json_schema_object)
{
	const std::set<std::string> types{"string", "integer", "number", "boolean", "array", "object"};
	for (const auto& tool : tool_table()) {
		auto schema = parse_json(tool.input_schema);
		ENGINE_REQUIRE(schema);
		const Json& s = schema.value();
		ENGINE_CHECK_EQ(s.find("type")->as_string(), std::string("object"));
		ENGINE_REQUIRE(s.find("properties") && s.find("properties")->is_object());
		ENGINE_CHECK(s.find("additionalProperties") && *s.find("additionalProperties") == Json(false));
		for (const auto& key : s.keys()) ENGINE_CHECK(key == "type" || key == "properties" || key == "required" || key == "additionalProperties");
		const Json& properties = *s.find("properties");
		for (std::size_t i = 0; i < properties.size(); ++i) {
			const Json& p = properties[i];
			ENGINE_CHECK(p.is_object());
			ENGINE_CHECK(p.find("type") && types.contains(p.find("type")->as_string()));
			ENGINE_CHECK(p.find("description") && !p.find("description")->as_string().empty());
			if (p.find("type")->as_string() == "array") ENGINE_CHECK(p.find("items") && types.contains(p.find("items")->find("type")->as_string()));
			if (const Json* options = p.find("enum")) ENGINE_CHECK(options->is_array() && options->size() > 0);
		}
		if (const Json* required = s.find("required"))
			for (const auto& name : required->items()) ENGINE_CHECK(properties.find(name.as_string()) != nullptr);
	}
	// tools/list carries each schema as an object, and read-only tools say so.
	const auto list = tool_list();
	const Json& tools = *list.find("tools");
	ENGINE_CHECK_EQ(tools.size(), tool_table().size());
	for (const auto& tool : tools.items()) {
		ENGINE_CHECK(tool.find("inputSchema")->is_object());
		ENGINE_CHECK(tool.find("annotations")->find("readOnlyHint")->is_bool());
	}
}

ENGINE_TEST(tool_arguments_are_checked_against_the_schema)
{
	const auto& entities = *find_tool("scene_entities");
	ENGINE_CHECK(check_arguments(entities, Json()));
	ENGINE_CHECK(check_arguments(entities, parsed("{\"filter\":\"a\",\"component\":\"mesh\",\"cursor\":0,\"limit\":200}")));
	const auto refused = [&](const ToolSpec& tool, std::string_view arguments, std::string_view why) {
		const auto checked = check_arguments(tool, parsed(arguments));
		ENGINE_REQUIRE(!checked);
		ENGINE_CHECK(mentions(checked.error().message, why));
	};
	refused(entities, "{\"other\":1}", "no argument \"other\"");
	refused(entities, "{\"limit\":\"5\"}", "\"limit\" must be an integer");
	refused(entities, "{\"limit\":2.5}", "\"limit\" must be an integer");
	refused(entities, "{\"limit\":201}", "at most 200");
	refused(entities, "{\"cursor\":-1}", "at least 0");
	refused(entities, "{\"component\":\"wheel\"}", "must be one of");
	refused(*find_tool("asset_info"), "{}", "needs the argument \"asset\"");
	refused(*find_tool("entity_set"), "{\"id\":1,\"position\":[1,2]}", "at least 3 items");
	refused(*find_tool("entity_set"), "{\"id\":1,\"position\":[1,2,\"3\"]}", "\"position\"[2] must be a number");
	const auto not_object = check_arguments(entities, parsed("[1]"));
	ENGINE_CHECK(!not_object);
}

// Milestone 12, slice 2a: the objects in an argument's list are checked too, member by member, and the refusal says where.
ENGINE_TEST(objects_inside_arguments_are_checked_against_the_schema)
{
	const auto& set = *find_tool("instances_set");
	ENGINE_CHECK(check_arguments(set, parsed("{\"id\":1,\"instance_revision\":5,\"set\":[{\"index\":0,\"position\":[1,2,3]},{\"index\":65535,\"rotation\":[0,0,0,1]}],"
	                                          "\"remove\":[1,2],\"add\":[{\"position\":[0,0,0],\"rotation\":[0,90,0],\"scale\":[1,1,1]}]}")));
	const auto refused = [&](std::string_view arguments, std::string_view why) {
		const auto checked = check_arguments(set, parsed(arguments));
		ENGINE_REQUIRE(!checked);
		if (!mentions(checked.error().message, why)) engine::test::report_failure(__FILE__, __LINE__, checked.error().message);
	};
	refused("{\"id\":1,\"add\":[{\"scale\":[1,1,1]}]}", "\"add\"[0] needs \"position\"");
	refused("{\"id\":1,\"set\":[{\"position\":[1,1,1]}]}", "\"set\"[0] needs \"index\"");
	refused("{\"id\":1,\"add\":[{\"position\":[1,1,1]},{\"position\":[1,1,1],\"size\":2}]}", "\"add\"[1] has no \"size\"");
	refused("{\"id\":1,\"add\":[{\"position\":[1,1]}]}", "\"add\"[0].position needs at least 3 items");
	refused("{\"id\":1,\"add\":[{\"position\":[1,1,\"1\"]}]}", "\"add\"[0].position[2] must be a number");
	refused("{\"id\":1,\"add\":[{\"position\":[1,1,1],\"rotation\":[1,2,3,4,5]}]}", "takes at most 4 items");
	refused("{\"id\":1,\"add\":[7]}", "\"add\"[0] must be an object");
	refused("{\"id\":1,\"add\":[]}", "needs at least 1 items");
	refused("{\"id\":1,\"remove\":[65536]}", "\"remove\"[0] must be at most 65535");
	refused("{\"id\":1,\"set\":[{\"index\":-1}]}", "\"set\"[0].index must be at least 0");
	refused("{\"id\":1,\"set\":[{\"index\":0.5}]}", "\"set\"[0].index must be an integer");
	// An object whose members the schema does not name takes any, as before.
	ENGINE_CHECK(check_arguments(*find_tool("game_input"), parsed("{\"axes\":{\"anything\":0.5}}")));
}

// Milestone 11 slice 4: the script tools take animation graphs too. script_check gains an optional `model` (a string);
// the other arguments stay as they were (31 tools then; Milestone 12's slice 2a added instances_get and instances_set, and
// Milestone 13's slices 1b, 2c and 3d script_profile, scripts_check and the four debug_* tools; Milestone 14's T1 tests_run and T3 guide).
ENGINE_TEST(script_check_takes_an_optional_model_for_animation_graphs)
{
	ENGINE_CHECK_EQ(tool_table().size(), std::size_t{45});
	const auto& check = *find_tool("script_check");
	auto schema = parse_json(check.input_schema);
	ENGINE_REQUIRE(schema);
	const Json& properties = *schema.value().find("properties");
	ENGINE_CHECK_EQ(properties.size(), std::size_t{3});
	ENGINE_REQUIRE(properties.find("model") != nullptr);
	ENGINE_CHECK_EQ(properties.find("model")->find("type")->as_string(), std::string("string"));
	std::vector<std::string> required;
	for (const auto& name : schema.value().find("required")->items()) required.push_back(name.as_string());
	ENGINE_CHECK((required == std::vector<std::string>{"asset", "text"}));
	ENGINE_CHECK(check_arguments(check, parsed("{\"asset\":\"Animation/Hero.animgraph\",\"text\":\"x\",\"model\":\"models/Mannequin.glb\"}")));
	ENGINE_CHECK(check_arguments(check, parsed("{\"asset\":\"Scripts/Door.lua\",\"text\":\"x\"}")));
	const auto numeric = check_arguments(check, parsed("{\"asset\":\"a\",\"text\":\"x\",\"model\":5}"));
	ENGINE_REQUIRE(!numeric);
	ENGINE_CHECK(mentions(numeric.error().message, "\"model\" must be a string"));
	// The descriptions say graphs are taken, and script_read and script_write keep their arguments.
	for (const char* name : {"script_read", "script_check", "script_write"}) ENGINE_CHECK(mentions(std::string(find_tool(name)->description), "animation graph"));
	ENGINE_CHECK(parse_json(find_tool("script_read")->input_schema).value().find("properties")->size() == 1);
	ENGINE_CHECK(parse_json(find_tool("script_write")->input_schema).value().find("properties")->size() == 3);
}

// Milestone 13, slice 3d: the script debugger's tools.
ENGINE_TEST(the_debug_tools_check_their_arguments)
{
	const auto& breakpoints = *find_tool("debug_breakpoints");
	ENGINE_CHECK(check_arguments(breakpoints, Json())); // Lists them.
	ENGINE_CHECK(check_arguments(breakpoints, parsed(R"({"script":"Scripts/S.lua","breakpoints":[{"line":5},{"line":7,"condition":"self.hp < 10"}],"break_on_error":true})")));
	ENGINE_CHECK(check_arguments(breakpoints, parsed(R"({"breakpoints":[]})")));
	const auto refused = [&](const char* tool, std::string_view arguments, std::string_view why) {
		const auto checked = check_arguments(*find_tool(tool), parsed(arguments));
		ENGINE_REQUIRE(!checked);
		if (!mentions(checked.error().message, why)) engine::test::report_failure(__FILE__, __LINE__, checked.error().message);
	};
	refused("debug_breakpoints", R"({"breakpoints":[{"line":0}]})", "at least 1");
	refused("debug_breakpoints", R"({"breakpoints":[{"condition":"x == 1"}]})", "needs \"line\"");
	refused("debug_breakpoints", R"({"breakpoints":[5]})", "must be an object");
	refused("debug_continue", "{}", "needs the argument \"how\"");
	refused("debug_continue", R"({"how":"abort"})", "must be one of");
	refused("debug_variables", R"({"limit":201})", "at most 200");
	refused("debug_variables", R"({"frame":-1})", "at least 0");
}

ENGINE_TEST(bytes_that_are_no_utf8_are_written_as_lua_writes_them)
{
	ENGINE_CHECK(is_utf8("") && is_utf8("a\\b\n") && is_utf8("\xc3\xa9") && is_utf8("\xf0\x9f\x98\x80"));
	ENGINE_CHECK(!is_utf8("\xff") && !is_utf8("a\xc3") && !is_utf8("\xa9") && !is_utf8("\xed\xa0\x80") && !is_utf8("\xc0\x80"));
	ENGINE_CHECK_EQ(escape_bytes("caf\xc3\xa9 \xff" "1\xc3", false), std::string("caf\xc3\xa9 \\2551\\195"));
	ENGINE_CHECK_EQ(escape_bytes("a\\b\x80", false), std::string("a\\b\\128"));
	ENGINE_CHECK_EQ(escape_bytes("a\\b\x80", true), std::string("a\\\\b\\128"));
	ENGINE_CHECK(cut_text("abcd", 4) == "abcd" && cut_text("abcde", 4) == "abcd" && cut_text("abc\xc3\xa9", 4) == "abc" && cut_text("\xf0\x9f\x98\x80z", 4) == "\xf0\x9f\x98\x80");
	ENGINE_CHECK_EQ(cut_text("\x80\x80\x80\x80\x80\x80", 4).size(), std::size_t{1}); // No character at all: some of it all the same.
	std::string every;
	for (int c = 0; c < 256; ++c) every += char(c);
	const auto read = parse_json(json_quote(escape_bytes(every, true))); // Nothing is lost on the way through JSON.
	ENGINE_REQUIRE(read);
	ENGINE_CHECK_EQ(read.value().as_string(), escape_bytes(every, true));
	ENGINE_CHECK(!mentions(read.value().as_string(), "\xEF\xBF\xBD"));
}

ENGINE_TEST(tool_results_and_base64)
{
	ENGINE_CHECK_EQ(to_json(ToolResult::text("hi").to_json()), std::string("{\"content\":[{\"type\":\"text\",\"text\":\"hi\"}],\"isError\":false}"));
	ENGINE_CHECK(*ToolResult::error("no").to_json().find("isError") == Json(true));
	ToolResult image;
	image.content.push_back({ToolContent::Kind::Image, {}, "AAAA", "image/png"});
	ENGINE_CHECK_EQ(to_json(image.to_json()), std::string("{\"content\":[{\"type\":\"image\",\"data\":\"AAAA\",\"mimeType\":\"image/png\"}],\"isError\":false}"));
	const auto encode = [](std::string_view text) { return base64({reinterpret_cast<const std::uint8_t*>(text.data()), text.size()}); };
	// RFC 4648's test vectors.
	ENGINE_CHECK_EQ(encode(""), std::string(""));
	ENGINE_CHECK_EQ(encode("f"), std::string("Zg=="));
	ENGINE_CHECK_EQ(encode("fo"), std::string("Zm8="));
	ENGINE_CHECK_EQ(encode("foo"), std::string("Zm9v"));
	ENGINE_CHECK_EQ(encode("foob"), std::string("Zm9vYg=="));
	ENGINE_CHECK_EQ(encode("fooba"), std::string("Zm9vYmE="));
	ENGINE_CHECK_EQ(encode("foobar"), std::string("Zm9vYmFy"));
	const std::uint8_t high[] = {0xFF, 0xFE, 0xFD};
	ENGINE_CHECK_EQ(base64(high), std::string("//79"));
}

// ---- Discovery files ----

ENGINE_TEST(discovery_files_are_written_read_and_chosen)
{
	const auto folder = scratch("discovery");
	EditorEndpoint me{current_process_id(), editor_pipe_name(current_process_id()), "D:/Games/Mine", "Scenes/a.scene"};
	ENGINE_REQUIRE(write_endpoint(folder, me));
	ENGINE_CHECK(std::filesystem::exists(folder / (std::to_string(me.pid) + ".json")));
	ENGINE_CHECK(!std::filesystem::exists(folder / (std::to_string(me.pid) + ".json.tmp")));
	auto found = find_endpoints(folder);
	ENGINE_REQUIRE(found.size() == 1);
	ENGINE_CHECK_EQ(found[0].project, me.project);
	ENGINE_CHECK_EQ(found[0].scene, me.scene);
	ENGINE_CHECK_EQ(found[0].pipe, std::string("\\\\.\\pipe\\GameEngine.Editor.") + std::to_string(me.pid));

	// A file naming a pipe that is not its editor's is not believed.
	ENGINE_CHECK(!parse_endpoint("{\"pid\":5,\"pipe\":\"\\\\\\\\.\\\\pipe\\\\other\"}"));
	ENGINE_CHECK(!parse_endpoint("{\"pid\":0,\"pipe\":\"x\"}"));
	ENGINE_CHECK(!parse_endpoint("not json"));

	// A file left by a process that has gone is skipped, and removed by remove_stale_endpoints.
	const auto ended = test::run_child(relay.wstring(), {L"--version"}, "");
	ENGINE_REQUIRE(ended.started);
	ENGINE_REQUIRE(write_endpoint(folder, {ended.pid, editor_pipe_name(ended.pid), "D:/Games/Gone", ""}));
	ENGINE_CHECK_EQ(find_endpoints(folder).size(), std::size_t(1));
	remove_stale_endpoints(folder);
	ENGINE_CHECK(!std::filesystem::exists(folder / (std::to_string(ended.pid) + ".json")));

	// Choosing: the only one; by project, in any spelling; none; several.
	const auto only = choose_endpoint(found, {});
	ENGINE_REQUIRE(only);
	ENGINE_CHECK_EQ(only.value().pid, me.pid);
	ENGINE_CHECK(choose_endpoint(found, "d:\\games\\mine\\"));
	const auto other = choose_endpoint(found, "D:/Games/Other");
	ENGINE_REQUIRE(!other);
	ENGINE_CHECK(other.error().code == ErrorCode::NotFound);
	ENGINE_CHECK(mentions(other.error().message, "D:/Games/Mine"));
	ENGINE_CHECK(choose_endpoint({}, {}).error().code == ErrorCode::NotFound);
	auto two = found;
	two.push_back({me.pid + 1, editor_pipe_name(me.pid + 1), "D:/Games/Two", ""});
	ENGINE_CHECK(choose_endpoint(two, {}).error().code == ErrorCode::InvalidArgument);
	const auto chosen = choose_endpoint(two, "D:/Games/Two");
	ENGINE_REQUIRE(chosen);
	ENGINE_CHECK_EQ(chosen.value().pid, me.pid + 1);

	remove_endpoint(folder, me.pid);
	ENGINE_CHECK(find_endpoints(folder).empty());
	std::filesystem::remove_all(folder);
}

// ---- The pipe, both ends in this process ----

namespace {

std::string test_pipe(const char* name) { return "\\\\.\\pipe\\GameEngine.Test." + std::string(name) + "." + std::to_string(current_process_id()); }

// The server's lines once some have come, or none after ten seconds.
std::vector<rpc::LineReader::Line> wait_for_lines(PipeServer& server)
{
	const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(10);
	for (;;) {
		auto lines = server.take_lines();
		if (!lines.empty() || std::chrono::steady_clock::now() > until) return lines;
		std::this_thread::sleep_for(std::chrono::milliseconds(2));
	}
}

bool wait_until(const std::function<bool()>& done)
{
	const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(10);
	while (!done()) {
		if (std::chrono::steady_clock::now() > until) return false;
		std::this_thread::sleep_for(std::chrono::milliseconds(2));
	}
	return true;
}

} // namespace

ENGINE_TEST(pipe_carries_lines_both_ways)
{
	PipeServer server;
	const auto name = test_pipe("both_ways");
	ENGINE_REQUIRE(server.start(name));
	std::atomic<int> woken{0};
	server.set_wake([&] { ++woken; });
	ENGINE_CHECK(!server.connected());
	PipeClient client;
	ENGINE_REQUIRE(client.connect(name, current_process_id(), 10000));
	ENGINE_CHECK(wait_until([&] { return server.connected(); }));
	ENGINE_REQUIRE(client.send("{\"one\":1}"));
	ENGINE_REQUIRE(client.send("{\"two\":2}"));
	auto lines = wait_for_lines(server);
	if (lines.size() < 2) {
		auto more = wait_for_lines(server);
		lines.insert(lines.end(), more.begin(), more.end());
	}
	ENGINE_REQUIRE(lines.size() == 2);
	ENGINE_CHECK_EQ(lines[0].text, std::string("{\"one\":1}"));
	ENGINE_CHECK_EQ(lines[1].text, std::string("{\"two\":2}"));
	ENGINE_CHECK(woken.load() >= 1);
	// A big message arrives whole.
	server.send(std::string(200000, 'a'));
	auto answer = client.receive(10000);
	ENGINE_REQUIRE(answer);
	ENGINE_CHECK_EQ(answer.value().text.size(), std::size_t(200000));
	// Nothing more: a timeout, not a closed pipe.
	const auto nothing = client.receive(50);
	ENGINE_REQUIRE(!nothing);
	ENGINE_CHECK(nothing.error().code == ErrorCode::Conflict);
	ENGINE_CHECK(client.is_open());
	// The server stops: the client sees the pipe close.
	server.stop();
	const auto closed = client.receive(10000);
	ENGINE_REQUIRE(!closed);
	ENGINE_CHECK(closed.error().code == ErrorCode::InvalidState);
}

ENGINE_TEST(pipe_takes_one_client_at_a_time)
{
	PipeServer server;
	const auto name = test_pipe("one_client");
	ENGINE_REQUIRE(server.start(name));
	PipeClient first, second;
	ENGINE_REQUIRE(first.connect(name, current_process_id(), 10000));
	ENGINE_CHECK(wait_until([&] { return server.connected(); }));
	const auto refused = second.connect(name, current_process_id(), 300);
	ENGINE_REQUIRE(!refused);
	ENGINE_CHECK(refused.error().code == ErrorCode::Conflict);
	ENGINE_CHECK(mentions(refused.error().message, "one at a time"));
	// The first leaves: the second gets in, and its lines reach the server.
	first.close();
	ENGINE_REQUIRE(second.connect(name, current_process_id(), 10000));
	ENGINE_REQUIRE(second.send("{\"from\":\"second\"}"));
	const auto lines = wait_for_lines(server);
	ENGINE_REQUIRE(lines.size() == 1);
	ENGINE_CHECK_EQ(lines[0].text, std::string("{\"from\":\"second\"}"));
}

ENGINE_TEST(pipe_never_gives_a_gone_clients_lines_or_answers_to_the_next)
{
	std::atomic<int> woken{0}; // Before the server, which may call its wake until it stops.
	PipeServer server;
	const auto name = test_pipe("gone_client");
	ENGINE_REQUIRE(server.start(name));
	// The first client sends two lines and leaves before either is taken: they are dropped.
	{
		server.set_wake([&] { ++woken; });
		PipeClient first;
		ENGINE_REQUIRE(first.connect(name, current_process_id(), 10000));
		ENGINE_CHECK(wait_until([&] { return server.connected(); }));
		ENGINE_REQUIRE(first.send("{\"from\":\"first\",\"id\":1}"));
		ENGINE_CHECK(wait_until([&] { return woken.load() >= 2; })); // One wake for the client, one for its line.
		first.close();
		ENGINE_CHECK(wait_until([&] { return !server.connected(); }));
	}
	ENGINE_CHECK(server.take_batch().lines.empty());
	// The second client's line is taken; it leaves before the answer is sent, and a third client connects.
	PipeClient second, third;
	ENGINE_REQUIRE(second.connect(name, current_process_id(), 10000));
	ENGINE_CHECK(wait_until([&] { return server.connected(); }));
	ENGINE_REQUIRE(second.send("{\"from\":\"second\",\"id\":1}"));
	PipeServer::Batch batch;
	ENGINE_CHECK(wait_until([&] {
		auto more = server.take_batch();
		batch.connection = more.connection;
		for (auto& line : more.lines) batch.lines.push_back(std::move(line));
		return !batch.lines.empty();
	}));
	ENGINE_REQUIRE(batch.lines.size() == 1);
	ENGINE_CHECK_EQ(batch.lines[0].text, std::string("{\"from\":\"second\",\"id\":1}"));
	ENGINE_CHECK(batch.connection != 0);
	ENGINE_CHECK(server.attached(batch.connection));
	second.close();
	ENGINE_CHECK(wait_until([&] { return !server.connected(); }));
	ENGINE_REQUIRE(third.connect(name, current_process_id(), 10000));
	ENGINE_CHECK(wait_until([&] { return server.connected(); }));
	ENGINE_CHECK(!server.attached(batch.connection));
	// The second client's answer, with the id the third would also use, does not reach the third.
	server.send_to(batch.connection, "{\"answer\":\"for second\",\"id\":1}");
	const auto now = server.take_batch();
	ENGINE_CHECK(now.connection != batch.connection);
	ENGINE_CHECK(server.attached(now.connection));
	server.send_to(now.connection, "{\"answer\":\"for third\"}");
	const auto line = third.receive(10000);
	ENGINE_REQUIRE(line);
	ENGINE_CHECK_EQ(line.value().text, std::string("{\"answer\":\"for third\"}"));
	const auto nothing = third.receive(100);
	ENGINE_REQUIRE(!nothing);
	ENGINE_CHECK(nothing.error().code == ErrorCode::Conflict);
}

ENGINE_TEST(pipe_is_refused_when_missing_taken_or_served_by_another_process)
{
	PipeClient client;
	const auto missing = client.connect(test_pipe("missing"), 0);
	ENGINE_REQUIRE(!missing);
	ENGINE_CHECK(missing.error().code == ErrorCode::NotFound);
	PipeServer server;
	const auto name = test_pipe("taken");
	ENGINE_REQUIRE(server.start(name));
	// A second server with the same name: the pipe is someone else's.
	PipeServer squatter;
	const auto taken = squatter.start(name);
	ENGINE_REQUIRE(!taken);
	ENGINE_CHECK(taken.error().code == ErrorCode::Conflict);
	// A discovery file naming another pid than the one serving the pipe is not trusted.
	const auto wrong = client.connect(name, current_process_id() + 4);
	ENGINE_REQUIRE(!wrong);
	ENGINE_CHECK(wrong.error().code == ErrorCode::PermissionDenied);
	ENGINE_CHECK(!client.is_open());
}

// ---- The relay as a child process ----

ENGINE_TEST(relay_answers_the_handshake_and_lists_the_tools)
{
	const auto folder = scratch("relay_handshake");
	const auto run = test::run_child(relay.wstring(), {L"--discovery-dir", folder.wstring()},
		lines({"{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{\"protocolVersion\":\"2025-06-18\",\"capabilities\":{},\"clientInfo\":{\"name\":\"test\",\"version\":\"1\"}}}",
			"{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}",
			"{\"jsonrpc\":\"2.0\",\"id\":\"p\",\"method\":\"ping\"}",
			"{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/list\"}",
			"",
			"{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"initialize\",\"params\":{\"protocolVersion\":\"2024-11-05\"}}",
			"{\"jsonrpc\":\"2.0\",\"id\":4,\"method\":\"initialize\",\"params\":{\"protocolVersion\":\"1999-01-01\"}}"}));
	ENGINE_REQUIRE(run.started);
	ENGINE_CHECK(!run.timed_out);
	ENGINE_CHECK_EQ(run.exit_code, DWORD(0));
	// Only protocol on stdout: every line a response, one for each request, in order; the notification has none.
	const auto list = responses(run.out);
	ENGINE_REQUIRE(list.size() == 5);
	ENGINE_CHECK(list[0].id == Json(1));
	const Json& init = list[0].result;
	ENGINE_CHECK_EQ(init.find("protocolVersion")->as_string(), std::string("2025-06-18"));
	ENGINE_CHECK(init.find("capabilities")->find("tools") != nullptr);
	ENGINE_CHECK_EQ(init.find("serverInfo")->find("name")->as_string(), std::string("engine_mcp"));
	// What it tells an assistant first: ask the guide, and which changes can be taken back. Files written cannot.
	const auto& instructions = init.find("instructions")->as_string();
	ENGINE_CHECK(mentions(instructions, "Ask guide how to do something"));
	ENGINE_CHECK(mentions(instructions, "Each change to the scene or to a material's values is one undo step"));
	ENGINE_CHECK(mentions(instructions, "scene_save, script_write and material_create cannot be undone"));
	ENGINE_CHECK(!mentions(instructions, "Every change is one undo step"));
	ENGINE_CHECK(list[1].id == Json("p"));
	ENGINE_CHECK(list[1].result.is_object() && list[1].result.size() == 0);
	ENGINE_CHECK(list[2].id == Json(2));
	ENGINE_CHECK(list[2].result == tool_list()); // The relay lists the same table the editor runs.
	ENGINE_CHECK_EQ(list[3].result.find("protocolVersion")->as_string(), std::string("2024-11-05"));
	ENGINE_CHECK_EQ(list[4].result.find("protocolVersion")->as_string(), std::string("2025-06-18"));
	// What it says goes to stderr.
	ENGINE_CHECK(mentions(run.err, "engine_mcp:"));
	std::filesystem::remove_all(folder);
}

ENGINE_TEST(relay_without_an_editor_says_how_to_start_one)
{
	const auto folder = scratch("relay_no_editor");
	const auto run = test::run_child(relay.wstring(), {L"--discovery-dir", folder.wstring()},
		lines({"{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/call\",\"params\":{\"name\":\"editor_status\",\"arguments\":{}}}",
			"{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/call\",\"params\":{\"name\":\"scene_entities\",\"arguments\":{\"limit\":\"x\"}}}"}));
	ENGINE_REQUIRE(run.started);
	ENGINE_CHECK_EQ(run.exit_code, DWORD(0));
	const auto list = responses(run.out);
	ENGINE_REQUIRE(list.size() == 2);
	ENGINE_CHECK(*list[0].result.find("isError") == Json(true));
	const auto text = result_text(list[0].result);
	ENGINE_CHECK(mentions(text, "engine_editor --mcp"));
	ENGINE_CHECK(mentions(text, "Edit > Allow MCP Control"));
	// Arguments are checked before any editor is looked for.
	ENGINE_CHECK(*list[1].result.find("isError") == Json(true));
	ENGINE_CHECK(mentions(result_text(list[1].result), "\"limit\" must be an integer"));
	std::filesystem::remove_all(folder);
}

// Milestone 14, slice T3: the guide is in the relay itself.
ENGINE_TEST(relay_answers_the_guide_without_an_editor)
{
	const auto folder = scratch("relay_guide");
	const auto ask = [](int id, std::string_view arguments) {
		return "{\"jsonrpc\":\"2.0\",\"id\":" + std::to_string(id) + ",\"method\":\"tools/call\",\"params\":{\"name\":\"guide\",\"arguments\":" + std::string(arguments) + "}}\n";
	};
	const auto run = test::run_child(relay.wstring(), {L"--discovery-dir", folder.wstring()},
		ask(1, "{}") + ask(2, R"({"about":"engine.raycast"})") + ask(3, R"({"about":"phisics"})") + ask(4, R"({"about":"headless"})") + ask(5, R"({"topic":"physics"})") + ask(6, R"({"about":"T\u00fcr"})"));
	ENGINE_REQUIRE(run.started);
	ENGINE_CHECK(!run.timed_out);
	const auto list = responses(run.out);
	ENGINE_REQUIRE(list.size() == 6);
	for (const int i : {0, 1, 2, 3, 5}) ENGINE_CHECK(*list[std::size_t(i)].result.find("isError") == Json(false));
	ENGINE_CHECK(mentions(result_text(list[0].result), "- `physics`: "));
	ENGINE_CHECK(result_text(list[1].result).starts_with("`engine.raycast(origin: Vec3, direction: Vec3, distance?: number, ignore?: Entity): RaycastHit?`\n"));
	ENGINE_CHECK(mentions(result_text(list[2].result), "- `physics`: "));
	// Its commands name the player beside this relay, as PowerShell takes it.
	const auto player = (relay.parent_path() / "engine_player.exe").generic_string();
	ENGINE_CHECK(mentions(result_text(list[3].result), "\n& '" + player + "' --headless . "));
	// An argument it does not have is refused, as with every tool.
	ENGINE_CHECK(!list[4].result.is_object() || *list[4].result.find("isError") == Json(true));
	std::filesystem::remove_all(folder);
}

ENGINE_TEST(discovery_files_say_whether_the_editor_is_elevated)
{
	const auto folder = scratch("discovery_elevated");
	EditorEndpoint me{current_process_id(), editor_pipe_name(current_process_id()), "D:/Games/Mine", "", true};
	ENGINE_CHECK(mentions(endpoint_json(me), "\"elevated\":true"));
	ENGINE_REQUIRE(write_endpoint(folder, me));
	auto found = find_endpoints(folder);
	ENGINE_REQUIRE(found.size() == 1);
	ENGINE_CHECK(found[0].elevated);
	me.elevated = false;
	ENGINE_CHECK(mentions(endpoint_json(me), "\"elevated\":false"));
	ENGINE_REQUIRE(write_endpoint(folder, me));
	found = find_endpoints(folder);
	ENGINE_REQUIRE(found.size() == 1);
	ENGINE_CHECK(!found[0].elevated);
	// A file from before Milestone 11 has no field: not elevated.
	const auto old = parse_endpoint("{\"version\":1,\"pid\":7,\"pipe\":\"\\\\\\\\.\\\\pipe\\\\GameEngine.Editor.7\",\"project\":\"\",\"scene\":\"\"}");
	ENGINE_REQUIRE(old);
	ENGINE_CHECK(!old.value().elevated);
	// The relay's answer: the elevation message only when Windows refused an elevated editor's pipe to a relay that is not
	// elevated; for a pipe not there or another failure, the usual answer with a hint; nothing when another client simply
	// holds the pipe.
	EditorEndpoint up{7, editor_pipe_name(7), "", "", true};
	ENGINE_CHECK_EQ(access_problem(up, ErrorCode::PermissionDenied, false), elevated_editor_message());
	ENGINE_CHECK(access_problem(up, ErrorCode::PermissionDenied, true).empty());
	ENGINE_CHECK(elevated_editor_hint(up, ErrorCode::PermissionDenied, false).empty());
	for (const auto code : {ErrorCode::NotFound, ErrorCode::Internal}) {
		ENGINE_CHECK(access_problem(up, code, false).empty());
		const auto hint = elevated_editor_hint(up, code, false);
		ENGINE_CHECK(mentions(hint, "runs as administrator"));
		ENGINE_CHECK(elevated_editor_hint(up, code, true).empty());
	}
	ENGINE_CHECK(access_problem(up, ErrorCode::Conflict, false).empty());
	ENGINE_CHECK(elevated_editor_hint(up, ErrorCode::Conflict, false).empty());
	up.elevated = false;
	ENGINE_CHECK(access_problem(up, ErrorCode::PermissionDenied, false).empty());
	ENGINE_CHECK(elevated_editor_hint(up, ErrorCode::NotFound, false).empty());
	const auto message = elevated_editor_message();
	ENGINE_CHECK(mentions(message, "runs as administrator"));
	ENGINE_CHECK(mentions(message, "start Claude Code the same way, or the editor without elevation"));
	std::filesystem::remove_all(folder);
}

ENGINE_TEST(relay_explains_an_elevated_editor_it_cannot_reach)
{
	// No elevated process is started (that would raise a UAC prompt): the test writes the discovery file an elevated
	// editor would, naming this process and a pipe that is not there. The relay that is not elevated gives its usual
	// "start an editor" answer and the hint that the file says the editor is elevated. (Refused access, the case of a live
	// elevated editor, gives elevated_editor_message() alone: checked in discovery_files_say_whether_the_editor_is_elevated.)
	const auto folder = scratch("relay_elevated");
	const auto pid = current_process_id();
	{
		std::ofstream out(folder / (std::to_string(pid) + ".json"), std::ios::binary);
		out << "{\"version\":1,\"pid\":" << pid << ",\"pipe\":\"\\\\\\\\.\\\\pipe\\\\GameEngine.Editor." << pid
			<< "\",\"project\":\"\",\"scene\":\"\",\"elevated\":true}\n";
	}
	const auto endpoints = find_endpoints(folder);
	ENGINE_REQUIRE(endpoints.size() == 1);
	const EditorEndpoint found_endpoint = endpoints.front();
	ENGINE_CHECK(found_endpoint.elevated);
	const auto run = test::run_child(relay.wstring(), {L"--discovery-dir", folder.wstring()},
		lines({"{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/call\",\"params\":{\"name\":\"editor_status\",\"arguments\":{}}}"}));
	ENGINE_REQUIRE(run.started);
	ENGINE_CHECK_EQ(run.exit_code, DWORD(0));
	const auto list = responses(run.out);
	ENGINE_REQUIRE(list.size() == 1);
	ENGINE_CHECK(*list[0].result.find("isError") == Json(true));
	const auto text = result_text(list[0].result);
	if (process_elevated()) {
		// Run as administrator, the relay is elevated too and the editor's file is no obstacle: there is no pipe.
		ENGINE_CHECK(mentions(text, "engine_editor --mcp"));
		ENGINE_CHECK(!mentions(text, "runs as administrator"));
	} else {
		ENGINE_CHECK(mentions(text, "engine_editor --mcp"));
		ENGINE_CHECK(mentions(text, elevated_editor_hint(found_endpoint, ErrorCode::NotFound, false)));
		ENGINE_CHECK(!mentions(text, "does not let this user in"));
	}
	std::filesystem::remove_all(folder);
}

ENGINE_TEST(relay_answers_protocol_faults_with_their_codes)
{
	const auto folder = scratch("relay_faults");
	const auto run = test::run_child(relay.wstring(), {L"--discovery-dir", folder.wstring()},
		lines({"not json", "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"resources/list\"}",
			"{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/call\",\"params\":{\"name\":\"no_such_tool\"}}",
			"{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"tools/call\",\"params\":{}}", "{\"jsonrpc\":\"2.0\",\"id\":4,\"result\":{}}",
			"{\"jsonrpc\":\"2.0\",\"id\":5,\"method\":\"ping\"}"}));
	ENGINE_REQUIRE(run.started);
	ENGINE_CHECK_EQ(run.exit_code, DWORD(0));
	const auto list = responses(run.out);
	ENGINE_REQUIRE(list.size() == 5); // The stray response gets no answer.
	const auto code = [](const rpc::Message& m) { return m.error ? int(*m.error->find("code")->as_integer()) : 0; };
	ENGINE_CHECK_EQ(code(list[0]), rpc::parse_error);
	ENGINE_CHECK(list[0].id.is_null());
	ENGINE_CHECK_EQ(code(list[1]), rpc::method_not_found);
	ENGINE_CHECK_EQ(code(list[2]), rpc::invalid_params);
	ENGINE_CHECK_EQ(code(list[3]), rpc::invalid_params);
	ENGINE_CHECK(list[4].id == Json(5));
	ENGINE_CHECK_EQ(code(list[4]), 0);
	std::filesystem::remove_all(folder);
}

ENGINE_TEST(relay_reports_an_editor_that_goes_mid_call)
{
	// A stand-in editor in this process: it takes the call, then closes the pipe without answering.
	const auto folder = scratch("relay_gone");
	PipeServer server;
	const auto pid = current_process_id();
	ENGINE_REQUIRE(server.start(editor_pipe_name(pid)));
	ENGINE_REQUIRE(write_endpoint(folder, {pid, editor_pipe_name(pid), "", ""}));
	bool took = false;
	const auto run = test::run_child(relay.wstring(), {L"--discovery-dir", folder.wstring()},
		lines({"{\"jsonrpc\":\"2.0\",\"id\":9,\"method\":\"tools/call\",\"params\":{\"name\":\"editor_status\"}}"}), [&] {
			if (took) return;
			for (const auto& line : server.take_lines()) {
				auto read = rpc::read_message(line.text);
				took = std::holds_alternative<rpc::Message>(read) && std::get<rpc::Message>(read).method == "tools/call";
			}
			if (took) server.stop();
		});
	ENGINE_REQUIRE(run.started);
	ENGINE_CHECK(took);
	const auto list = responses(run.out);
	ENGINE_REQUIRE(list.size() == 1);
	ENGINE_CHECK(list[0].id == Json(9));
	ENGINE_CHECK(*list[0].result.find("isError") == Json(true));
	ENGINE_CHECK(mentions(result_text(list[0].result), "closed the connection during the call"));
	std::filesystem::remove_all(folder);
}

// Review of Milestone 12's fix F4: an editor's answer over the pipe's 16 MiB line limit is dropped by the reader. The
// relay used to wait for its timeout (601 s twice at 100,000 entities); it answers an error at once with the call's
// id, skips the rest of that line and the next call works.
ENGINE_TEST(relay_answers_an_error_at_once_for_an_editor_answer_over_16_mib)
{
	const auto folder = scratch("relay_too_long");
	PipeServer server;
	const auto pid = current_process_id();
	ENGINE_REQUIRE(server.start(editor_pipe_name(pid)));
	ENGINE_REQUIRE(write_endpoint(folder, {pid, editor_pipe_name(pid), "", ""}));
	int calls = 0;
	const auto started = std::chrono::steady_clock::now();
	const auto run = test::run_child(relay.wstring(), {L"--discovery-dir", folder.wstring(), L"--call-timeout", L"50"},
		lines({"{\"jsonrpc\":\"2.0\",\"id\":7,\"method\":\"tools/call\",\"params\":{\"name\":\"editor_status\"}}",
			"{\"jsonrpc\":\"2.0\",\"id\":8,\"method\":\"tools/call\",\"params\":{\"name\":\"editor_status\"}}"}),
		[&] {
			for (const auto& line : server.take_lines()) {
				auto read = rpc::read_message(line.text);
				if (!std::holds_alternative<rpc::Message>(read)) continue;
				const auto& request = std::get<rpc::Message>(read);
				if (request.method != "tools/call") continue;
				++calls;
				// The first answer is 17 MiB of text; the second a short one.
				const std::string text = calls == 1 ? std::string(17u << 20, 'x') : std::string("fine");
				server.send(rpc::response(request.id,
					Json::object({{"content", Json::array({Json::object({{"type", "text"}, {"text", text}})})}})));
			}
		});
	const auto seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
	ENGINE_REQUIRE(run.started);
	ENGINE_CHECK_EQ(run.exit_code, DWORD(0));
	ENGINE_CHECK_EQ(calls, 2);
	ENGINE_CHECK(seconds < 40.0); // Not the 50 s call timeout.
	const auto list = responses(run.out);
	ENGINE_REQUIRE(list.size() == 2);
	ENGINE_CHECK(list[0].id == Json(7));
	ENGINE_CHECK(*list[0].result.find("isError") == Json(true));
	ENGINE_CHECK(mentions(result_text(list[0].result), "over 16 MiB"));
	ENGINE_CHECK(list[1].id == Json(8));
	ENGINE_CHECK_EQ(result_text(list[1].result), std::string("fine"));
	server.stop();
	std::filesystem::remove_all(folder);
}
