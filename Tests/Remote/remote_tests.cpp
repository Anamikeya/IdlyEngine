// Engine/Remote (Milestone 10): the JSON writer's escapes, numbers and structure, and PNG encoding checked by its
// header, its CRC and decoding it again. The MCP bridge's reader, JSON-RPC, tools and pipe are in remote_mcp_tests.cpp.
#include "engine/test/test.h"

#include <engine/assets/importers.h>
#include <engine/remote/json.h>
#include <engine/remote/png.h>

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <string>
#include <vector>

using namespace engine;
using namespace engine::remote;

ENGINE_TEST(json_strings_escape_quotes_backslashes_and_control_characters)
{
	ENGINE_CHECK_EQ(json_quote("plain"), std::string("\"plain\""));
	ENGINE_CHECK_EQ(json_quote("say \"hi\" \\ there"), std::string("\"say \\\"hi\\\" \\\\ there\""));
	ENGINE_CHECK_EQ(json_quote("a\nb\rc\td\be\ff"), std::string("\"a\\nb\\rc\\td\\be\\ff\""));
	ENGINE_CHECK_EQ(json_quote(std::string("nul\0x\x01\x1f\x7f", 8)), std::string("\"nul\\u0000x\\u0001\\u001f\\u007f\""));
	// UTF-8 is kept as it is, and '/' needs no escape.
	ENGINE_CHECK_EQ(json_quote("caf\xC3\xA9 / \xE2\x9C\x93"), std::string("\"caf\xC3\xA9 / \xE2\x9C\x93\""));
	ENGINE_CHECK_EQ(json_quote(""), std::string("\"\""));
}

ENGINE_TEST(json_strings_replace_bytes_that_are_not_utf8)
{
	const std::string replacement = "\xEF\xBF\xBD";
	// Well-formed sequences of every length, up to U+10FFFF, are kept.
	ENGINE_CHECK_EQ(json_quote("\xC2\x80\xDF\xBF\xE0\xA0\x80\xED\x9F\xBF\xEF\xBF\xBF\xF0\x90\x80\x80\xF4\x8F\xBF\xBF"),
		std::string("\"\xC2\x80\xDF\xBF\xE0\xA0\x80\xED\x9F\xBF\xEF\xBF\xBF\xF0\x90\x80\x80\xF4\x8F\xBF\xBF\""));
	// A lone byte (a Lua string.char(255) or string.char(200)), a lone continuation byte.
	ENGINE_CHECK_EQ(json_quote("bad \xFF"), "\"bad " + replacement + "\"");
	ENGINE_CHECK_EQ(json_quote("\xC8x"), "\"" + replacement + "x\"");
	ENGINE_CHECK_EQ(json_quote("a\x80" "b"), "\"a" + replacement + "b\"");
	// Overlong forms, a surrogate, above U+10FFFF: each byte is replaced, the text after goes on.
	ENGINE_CHECK_EQ(json_quote("\xC0\xAF"), "\"" + replacement + replacement + "\"");
	ENGINE_CHECK_EQ(json_quote("\xE0\x80\xAF"), "\"" + replacement + replacement + replacement + "\"");
	ENGINE_CHECK_EQ(json_quote("\xED\xA0\x80"), "\"" + replacement + replacement + replacement + "\"");
	ENGINE_CHECK_EQ(json_quote("\xF4\x90\x80\x80!"), "\"" + replacement + replacement + replacement + replacement + "!\"");
	// A sequence cut short at the end (a text cut at a length limit), then one cut short by an ASCII byte.
	ENGINE_CHECK_EQ(json_quote("ok\xE2\x9C"), "\"ok" + replacement + replacement + "\"");
	ENGINE_CHECK_EQ(json_quote("\xE2\x9C\"x"), "\"" + replacement + replacement + "\\\"x\"");
	// Keys too.
	JsonWriter w;
	w.begin_object().key("k\xFF").string("v").end_object();
	ENGINE_CHECK_EQ(w.text(), "{\"k" + replacement + "\":\"v\"}");
}

ENGINE_TEST(json_numbers_are_the_shortest_that_read_back_the_same)
{
	ENGINE_CHECK_EQ(json_number(0.0), std::string("0"));
	ENGINE_CHECK_EQ(json_number(-0.0), std::string("0"));
	ENGINE_CHECK_EQ(json_number(1.0), std::string("1"));
	ENGINE_CHECK_EQ(json_number(-2.5), std::string("-2.5"));
	ENGINE_CHECK_EQ(json_number(0.1), std::string("0.1"));
	ENGINE_CHECK_EQ(json_number(0.1 + 0.2), std::string("0.30000000000000004"));
	ENGINE_CHECK_EQ(json_number(1e21), std::string("1e+21"));
	ENGINE_CHECK_EQ(json_number(1.5e-7), std::string("1.5e-07"));
	ENGINE_CHECK_EQ(json_number(123456789.0), std::string("123456789"));
	// A float is written as the float it is, not as the double it widens to.
	ENGINE_CHECK_EQ(json_number(0.3f), std::string("0.3"));
	ENGINE_CHECK_EQ(json_number(1.0f / 3.0f), std::string("0.33333334"));
	// JSON has no NaN or infinity.
	ENGINE_CHECK_EQ(json_number(std::numeric_limits<double>::quiet_NaN()), std::string("null"));
	ENGINE_CHECK_EQ(json_number(std::numeric_limits<double>::infinity()), std::string("null"));
	ENGINE_CHECK_EQ(json_number(-std::numeric_limits<float>::infinity()), std::string("null"));
	// Every number reads back exactly.
	for (const double x : {0.1, 1.0 / 3.0, 2.0 / 3.0, 6.02214076e23, -1.7976931348623157e308, 4.9406564584124654e-324, 16.666667}) {
		const auto text = json_number(x);
		// Not std::stod: Android's strtod reads the smallest number right and sets ERANGE, which stod turns into an exception.
		ENGINE_CHECK(std::strtod(text.c_str(), nullptr) == x);
	}
}

ENGINE_TEST(json_objects_and_arrays_keep_their_order_and_commas)
{
	JsonWriter w;
	ENGINE_CHECK(!w.complete());
	w.begin_object();
	w.key("b").integer(-3);
	w.key("a").begin_array().number(1.5).boolean(true).null().string("x").begin_object().end_object().begin_array().end_array().end_array();
	w.key("k\"ey").unsigned_integer(18446744073709551615ull);
	w.key("n").integer(std::numeric_limits<std::int64_t>::min());
	w.key("f").boolean(false);
	w.end_object();
	ENGINE_CHECK(w.complete());
	ENGINE_CHECK_EQ(w.text(), std::string("{\"b\":-3,\"a\":[1.5,true,null,\"x\",{},[]],\"k\\\"ey\":18446744073709551615,\"n\":-9223372036854775808,\"f\":false}"));
	JsonWriter top;
	top.string("alone");
	ENGINE_CHECK(top.complete());
	ENGINE_CHECK_EQ(top.text(), std::string("\"alone\""));
}

namespace {

std::vector<std::uint8_t> gradient(std::uint32_t width, std::uint32_t height)
{
	std::vector<std::uint8_t> rgba(std::size_t(width) * height * 4);
	for (std::uint32_t y = 0; y < height; ++y)
		for (std::uint32_t x = 0; x < width; ++x) {
			auto* p = &rgba[(std::size_t(y) * width + x) * 4];
			p[0] = std::uint8_t(x * 255 / (width - 1));
			p[1] = std::uint8_t(y * 255 / (height - 1));
			p[2] = std::uint8_t((x * 7 + y * 13) & 0xFF);
			p[3] = std::uint8_t(x % 2 ? 255 : 128);
		}
	return rgba;
}

} // namespace

ENGINE_TEST(png_crc_matches_the_standard_check_value)
{
	const std::string text = "123456789";
	ENGINE_CHECK_EQ(png_crc({reinterpret_cast<const std::uint8_t*>(text.data()), text.size()}), std::uint32_t{0xCBF43926u});
	const std::string iend = "IEND";
	ENGINE_CHECK_EQ(png_crc({reinterpret_cast<const std::uint8_t*>(iend.data()), iend.size()}), std::uint32_t{0xAE426082u});
}

ENGINE_TEST(png_round_trips_through_the_image_importer)
{
	const std::uint32_t width = 37, height = 21; // Odd sizes: no row padding hides.
	const auto rgba = gradient(width, height);
	const auto png = encode_png(rgba, width, height);
	ENGINE_REQUIRE(static_cast<bool>(png));
	const auto& bytes = png.value();
	const auto header = read_png_header(bytes);
	ENGINE_REQUIRE(header.has_value());
	ENGINE_CHECK_EQ(header->width, width);
	ENGINE_CHECK_EQ(header->height, height);
	ENGINE_CHECK_EQ(int(header->bit_depth), 8);
	ENGINE_CHECK_EQ(int(header->color_type), 6); // RGBA.
	// The last chunk is IEND, with its CRC.
	ENGINE_REQUIRE(bytes.size() > 12);
	const std::vector<std::uint8_t> tail(bytes.end() - 12, bytes.end());
	ENGINE_CHECK((tail == std::vector<std::uint8_t>{0, 0, 0, 0, 'I', 'E', 'N', 'D', 0xAE, 0x42, 0x60, 0x82}));
	// Decoded again, every pixel is as it was, rows top to bottom.
	const auto decoded = assets::import_image(bytes);
	ENGINE_REQUIRE(static_cast<bool>(decoded));
	ENGINE_CHECK_EQ(decoded.value().width, width);
	ENGINE_CHECK_EQ(decoded.value().height, height);
	ENGINE_CHECK(decoded.value().pixels == rgba);
	// The same pixels give the same bytes.
	const auto again = encode_png(rgba, width, height);
	ENGINE_REQUIRE(static_cast<bool>(again));
	ENGINE_CHECK(again.value() == bytes);
}

ENGINE_TEST(png_refuses_wrong_sizes_and_damaged_headers)
{
	const auto rgba = gradient(4, 4);
	ENGINE_CHECK(!encode_png(rgba, 4, 5));
	ENGINE_CHECK(!encode_png(rgba, 0, 4));
	ENGINE_CHECK(!encode_png({}, 0, 0));
	const auto png = encode_png(rgba, 4, 4);
	ENGINE_REQUIRE(static_cast<bool>(png));
	auto damaged = png.value();
	damaged[16 + 3] ^= 1; // The width, under IHDR's CRC.
	ENGINE_CHECK(!read_png_header(damaged).has_value());
	auto not_png = png.value();
	not_png[1] = 'X';
	ENGINE_CHECK(!read_png_header(not_png).has_value());
	ENGINE_CHECK(!read_png_header(std::vector<std::uint8_t>(png.value().begin(), png.value().begin() + 20)).has_value());
}
