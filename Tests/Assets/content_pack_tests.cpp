// Content sources and packs (Milestone 7, slice 1): SHA-256, the pack format written and read, every kind of damage
// refused, and an asset database reading the sample from a pack exactly as from its folder, which it cannot change.
#include "engine/assets/asset_database.h"
#include "engine/assets/content_pack.h"
#include "engine/assets/content_source.h"
#include "engine/test/test.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <string>
#include <vector>

using namespace engine;
using namespace engine::assets;
namespace fs = std::filesystem;

namespace {

const fs::path sample_assets = fs::path(GAMEENGINE_TEST_SAMPLES_DIR) / "PhysicsShooter" / "Assets";

std::vector<std::uint8_t> bytes_of(std::string_view text) { return {text.begin(), text.end()}; }

fs::path scratch(const std::string& name)
{
	const auto folder = fs::temp_directory_path() / ("engine-pack-" + name);
	fs::remove_all(folder);
	fs::create_directories(folder);
	return folder;
}

std::vector<std::uint8_t> file_bytes(const fs::path& file)
{
	std::ifstream in(file, std::ios::binary);
	return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void write_bytes(const fs::path& file, const std::vector<std::uint8_t>& bytes)
{
	std::ofstream out(file, std::ios::binary | std::ios::trunc);
	out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

std::uint64_t little(const std::vector<std::uint8_t>& b, std::size_t at, int n)
{
	std::uint64_t v = 0;
	for (int i = 0; i < n; ++i) v |= std::uint64_t(b[at + std::size_t(i)]) << (8 * i);
	return v;
}

// A pack whose index is changed by `change` and whose index hash is made to match again, so only the change is wrong.
std::vector<std::uint8_t> with_index(std::vector<std::uint8_t> pack, const std::function<void(std::vector<std::uint8_t>&)>& change)
{
	const auto offset = static_cast<std::size_t>(little(pack, 16, 8));
	std::vector<std::uint8_t> index(pack.begin() + std::ptrdiff_t(offset), pack.end());
	change(index);
	pack.resize(offset);
	pack.insert(pack.end(), index.begin(), index.end());
	for (int i = 0; i < 8; ++i) pack[std::size_t(24 + i)] = std::uint8_t(index.size() >> (8 * i));
	const auto hash = sha256(index);
	std::copy(hash.begin(), hash.end(), pack.begin() + 32);
	return pack;
}

std::string open_error(const fs::path& file)
{
	const auto opened = ContentPack::open(file);
	return opened ? std::string() : opened.error().message;
}

bool contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

} // namespace

ENGINE_TEST(sha256_gives_the_standard_digests)
{
	ENGINE_CHECK_EQ(to_hex(sha256({})), std::string("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));
	ENGINE_CHECK_EQ(to_hex(sha256(bytes_of("abc"))), std::string("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
	ENGINE_CHECK_EQ(to_hex(sha256(bytes_of("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"))),
		std::string("248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"));
	const std::vector<std::uint8_t> million(1'000'000, 'a');
	ENGINE_CHECK_EQ(to_hex(sha256(million)), std::string("cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0"));
}

ENGINE_TEST(a_pack_holds_its_files_in_path_order_and_the_same_files_give_the_same_bytes)
{
	const auto folder = scratch("round-trip");
	const auto big = folder / "big.bin";
	std::vector<std::uint8_t> large(3'000'017);
	for (std::size_t i = 0; i < large.size(); ++i) large[i] = std::uint8_t(i * 31 + i / 7);
	write_bytes(big, large);
	std::vector<PackFile> files{{"textures/b.png", bytes_of("bee")}, {"a.lua", bytes_of("return {}")}, {"models/big.glb", big}, {"empty.material", std::vector<std::uint8_t>{}}};
	const auto written = write_pack(folder / "one.pak", files);
	ENGINE_REQUIRE(static_cast<bool>(written));
	ENGINE_CHECK_EQ(written.value().size(), std::size_t{4});
	ENGINE_CHECK_EQ(written.value().front().path, std::string("a.lua"));
	const auto pack = ContentPack::open(folder / "one.pak");
	ENGINE_REQUIRE(static_cast<bool>(pack));
	const auto listed = pack.value()->list().value();
	std::vector<std::string> paths;
	for (const auto& f : listed) paths.push_back(f.path);
	ENGINE_CHECK(paths == (std::vector<std::string>{"a.lua", "empty.material", "models/big.glb", "textures/b.png"}));
	ENGINE_CHECK_EQ(listed[2].size, std::uint64_t{3'000'017});
	ENGINE_CHECK(pack.value()->read("textures/b.png", 100).value() == bytes_of("bee"));
	ENGINE_CHECK(pack.value()->read("models/big.glb", 4'000'000).value() == large);
	ENGINE_CHECK(pack.value()->read("empty.material", 100).value().empty());
	ENGINE_CHECK(!pack.value()->writable());
	ENGINE_CHECK(pack.value()->read("missing.lua", 100).error().code == ErrorCode::NotFound);
	ENGINE_CHECK(pack.value()->read("models/big.glb", 1000).error().code == ErrorCode::InvalidArgument);
	// The same files in another order give the same pack, byte for byte.
	std::reverse(files.begin(), files.end());
	ENGINE_REQUIRE(static_cast<bool>(write_pack(folder / "two.pak", files)));
	ENGINE_CHECK(file_bytes(folder / "one.pak") == file_bytes(folder / "two.pak"));
	ENGINE_CHECK(!fs::exists(folder / "two.pak.tmp"));
	fs::remove_all(folder);
}

ENGINE_TEST(write_pack_refuses_paths_a_pack_cannot_hold)
{
	const auto folder = scratch("refused");
	for (const char* path : {"../out.lua", "/abs.lua", "C:/drive.lua", "a\\b.lua", "a/./b.lua", "", "con.png"})
		ENGINE_CHECK(!write_pack(folder / "bad.pak", {{path, bytes_of("x")}}));
	ENGINE_CHECK(!write_pack(folder / "twice.pak", {{"a.lua", bytes_of("x")}, {"a.lua", bytes_of("y")}}));
	ENGINE_CHECK(!write_pack(folder / "missing.pak", {{"a.lua", folder / "no-such-file"}}));
	ENGINE_CHECK(!fs::exists(folder / "bad.pak") && !fs::exists(folder / "missing.pak") && !fs::exists(folder / "missing.pak.tmp"));
	fs::remove_all(folder);
}

ENGINE_TEST(a_damaged_pack_is_refused_and_says_so)
{
	const auto folder = scratch("damaged");
	ENGINE_REQUIRE(static_cast<bool>(write_pack(folder / "good.pak", {{"a.lua", bytes_of("return 1")}, {"b.lua", bytes_of("return 2")}})));
	const auto good = file_bytes(folder / "good.pak");
	const auto variant = [&](const char* name, std::vector<std::uint8_t> bytes) {
		write_bytes(folder / name, bytes);
		return folder / name;
	};
	// A file's bytes changed: the pack opens, the file does not read.
	auto flipped = good;
	flipped[64] ^= 1;
	const auto data = ContentPack::open(variant("data.pak", flipped));
	ENGINE_REQUIRE(static_cast<bool>(data));
	const auto read = data.value()->read("a.lua", 100);
	ENGINE_CHECK(!read && contains(read.error().message, "does not match its hash"));
	ENGINE_CHECK(static_cast<bool>(data.value()->read("b.lua", 100)));
	// The index changed, the header cut, another file altogether, a later version.
	auto index = good;
	index.back() ^= 1;
	ENGINE_CHECK(contains(open_error(variant("index.pak", index)), "does not match its hash"));
	ENGINE_CHECK(contains(open_error(variant("short.pak", std::vector<std::uint8_t>(good.begin(), good.begin() + 40))), "shorter than its header"));
	ENGINE_CHECK(contains(open_error(variant("cut.pak", std::vector<std::uint8_t>(good.begin(), good.end() - 3))), "does not fit"));
	auto other = good;
	other[0] = 'X';
	ENGINE_CHECK(contains(open_error(variant("other.pak", other)), "is not a content pack"));
	auto later = good;
	later[8] = 2;
	ENGINE_CHECK(contains(open_error(variant("later.pak", later)), "version 2"));
	ENGINE_CHECK(open_error(folder / "absent.pak").find("cannot be opened") != std::string::npos);
	// Indexes with a matching hash that are still wrong: a path out of the root, out of order, outside the data.
	ENGINE_CHECK(contains(open_error(variant("escape.pak", with_index(good, [](auto& i) { i[2] = '.'; i[3] = '.'; i[4] = '/'; }))), "outside its root"));
	ENGINE_CHECK(contains(open_error(variant("order.pak", with_index(good, [](auto& i) { i[2] = 'z'; }))), "not in path order"));
	ENGINE_CHECK(contains(open_error(variant("outside.pak", with_index(good, [](auto& i) { i[2 + 5 + 8] = 0xff; }))), "outside its data"));
	ENGINE_CHECK(contains(open_error(variant("extra.pak", with_index(good, [](auto& i) { i.push_back(0); }))), "past its last file"));
	ENGINE_CHECK(open_error(folder / "good.pak").empty());
	fs::remove_all(folder);
}

ENGINE_TEST(an_asset_database_reads_the_sample_from_a_pack_as_from_its_folder)
{
	const auto folder = scratch("sample");
	const auto source = folder_content(sample_assets);
	ENGINE_REQUIRE(static_cast<bool>(source));
	std::vector<PackFile> files;
	const auto listed = source.value()->list(); // Held: a loop over a temporary's value() would dangle.
	ENGINE_REQUIRE(static_cast<bool>(listed));
	for (const auto& f : listed.value()) files.push_back({f.path, sample_assets / fs::path(std::u8string(f.path.begin(), f.path.end()))});
	ENGINE_REQUIRE(static_cast<bool>(write_pack(folder / "sample.pak", files)));
	auto pack = ContentPack::open(folder / "sample.pak");
	ENGINE_REQUIRE(static_cast<bool>(pack));
	auto from_folder = AssetDatabase::open(sample_assets);
	auto from_pack = AssetDatabase::open(std::shared_ptr<const ContentSource>(pack.value()));
	ENGINE_REQUIRE(static_cast<bool>(from_folder) && static_cast<bool>(from_pack));
	ENGINE_REQUIRE(static_cast<bool>(from_folder.value().scan()) && static_cast<bool>(from_pack.value().scan()));
	ENGINE_CHECK(from_pack.value().root().empty());
	const auto catalogue = from_folder.value().assets(), packed = from_pack.value().assets();
	ENGINE_REQUIRE(catalogue.size() == packed.size());
	ENGINE_CHECK(catalogue.size() > 40);
	ENGINE_CHECK(from_pack.value().issues().size() == from_folder.value().issues().size());
	std::size_t loaded = 0;
	for (std::size_t i = 0; i < catalogue.size(); ++i) {
		const auto& a = catalogue[i];
		const auto& b = packed[i];
		ENGINE_REQUIRE(a.id == b.id && a.path == b.path && a.type == b.type && a.settings == b.settings && a.events == b.events && a.source_bytes == b.source_bytes);
		auto& left = from_folder.value();
		auto& right = from_pack.value();
		switch (a.type) {
		case AssetType::Mesh: {
			const auto x = left.load_mesh(a.id), y = right.load_mesh(b.id);
			ENGINE_REQUIRE(static_cast<bool>(x) && static_cast<bool>(y));
			ENGINE_CHECK(x.value().data->vertices == y.value().data->vertices && x.value().data->indices == y.value().data->indices &&
				x.value().data->skin.joints == y.value().data->skin.joints && x.value().data->skin.influences == y.value().data->skin.influences &&
				x.value().data->skin.bindings.size() == y.value().data->skin.bindings.size() && x.value().data->clips == y.value().data->clips);
			break;
		}
		case AssetType::Texture: {
			const auto x = left.load_texture(a.id), y = right.load_texture(b.id);
			ENGINE_REQUIRE(static_cast<bool>(x) && static_cast<bool>(y));
			ENGINE_CHECK(x.value().data->width == y.value().data->width && x.value().data->pixels == y.value().data->pixels);
			break;
		}
		case AssetType::Material: {
			const auto x = left.load_material(a.id), y = right.load_material(b.id);
			ENGINE_REQUIRE(static_cast<bool>(x) && static_cast<bool>(y));
			ENGINE_CHECK(*x.value().data == *y.value().data);
			break;
		}
		case AssetType::Effect: {
			const auto x = left.load_effect(a.id), y = right.load_effect(b.id);
			ENGINE_REQUIRE(static_cast<bool>(x) && static_cast<bool>(y));
			ENGINE_CHECK(*x.value().data == *y.value().data);
			break;
		}
		case AssetType::AnimGraph: {
			const auto x = left.load_animgraph(a.id), y = right.load_animgraph(b.id);
			ENGINE_REQUIRE(static_cast<bool>(x) && static_cast<bool>(y));
			ENGINE_CHECK(*x.value().data == *y.value().data);
			break;
		}
		case AssetType::Environment: {
			const auto x = left.load_environment(a.id), y = right.load_environment(b.id);
			ENGINE_REQUIRE(static_cast<bool>(x) && static_cast<bool>(y));
			ENGINE_CHECK(x.value().data->width == y.value().data->width && x.value().data->pixels == y.value().data->pixels);
			break;
		}
		case AssetType::Script:
			ENGINE_CHECK(pack.value()->read(b.path, 1 << 20).value() == file_bytes(sample_assets / fs::path(std::u8string(a.path.begin(), a.path.end()))));
			break;
		default:
			continue;
		}
		++loaded;
	}
	ENGINE_CHECK(loaded == catalogue.size());
	ENGINE_CHECK(from_pack.value().find_missing().empty());
	fs::remove_all(folder);
}

ENGINE_TEST(a_packs_asset_database_cannot_be_changed)
{
	const auto folder = scratch("read-only");
	ENGINE_REQUIRE(static_cast<bool>(write_pack(folder / "p.pak", {{"materials/a.material", bytes_of("ENGINE_MATERIAL 1\n")}, {"models/m.obj", bytes_of("v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n")}})));
	auto pack = ContentPack::open(folder / "p.pak");
	ENGINE_REQUIRE(static_cast<bool>(pack));
	auto db = AssetDatabase::open(std::shared_ptr<const ContentSource>(pack.value()));
	ENGINE_REQUIRE(static_cast<bool>(db));
	ENGINE_REQUIRE(static_cast<bool>(db.value().scan()));
	const auto material = db.value().find(std::string_view("materials/a.material"));
	const auto model = db.value().find(std::string_view("models/m.obj"));
	ENGINE_REQUIRE(material.has_value() && model.has_value());
	const auto read_only = [](const auto& r) { return !r && r.error().code == ErrorCode::InvalidState && contains(r.error().message, "content pack"); };
	ENGINE_CHECK(read_only(db.value().create_material("materials/b.material", {})));
	ENGINE_CHECK(read_only(db.value().save_material(material->id, {})));
	ENGINE_CHECK(read_only(db.value().create_effect("effects/e.effect", {})));
	ENGINE_CHECK(read_only(db.value().create_script("s.lua", "return {}")));
	ENGINE_CHECK(read_only(db.value().set_clip_events(model->id, {})));
	ENGINE_CHECK(read_only(db.value().move(material->id, "materials/c.material")));
	ENGINE_CHECK(read_only(db.value().remove_redirectors(std::vector<std::string>{"x"})));
	ENGINE_CHECK(read_only(db.value().import_file(folder / "p.pak")));
	ENGINE_CHECK(static_cast<bool>(db.value().load_material(material->id)));
	ENGINE_CHECK(static_cast<bool>(db.value().load_mesh(model->id)));
	ENGINE_CHECK(db.value().assets().size() == 2);
	fs::remove_all(folder);
}
