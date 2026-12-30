// What compressing a game's textures costs and what it does to pictures (Milestone 14, slice 6a): a tool that prints, not a
// test. docs/evidence/m14-textures/README.md has a run.
//
//   texture_cook_report --pack <project> <file.pak> <astc|bc|none>     plans and writes the pack, whether a player can draw it
//                                                                   or not, and prints the times and sizes
//   texture_cook_report --errors <folder> [<longest side>]          every *_Color and *_Normal picture under it, and every
//                                                                   *_AO, *_Roughness and *_Metallic together as one mask, in
//                                                                   every format, decoded again: CSV
#include "../Package/block_decode.h"

#include <engine/assets/importers.h>
#include <engine/package/cook.h>
#include <engine/runtime/project_settings.h>

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <thread>
#include <tuple>

using namespace engine;
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

namespace {

double seconds(Clock::time_point since) { return std::chrono::duration<double>(Clock::now() - since).count(); }

int pack(const fs::path& project, const fs::path& file, std::string_view word)
{
	const auto target = package::texture_target(word);
	auto settings = runtime::read_project_settings(project);
	if (!target || !settings) {
		std::fprintf(stderr, "%s\n", target ? settings.error().message.c_str() : "astc, bc or none");
		return 1;
	}
	settings.value().compress_textures = true;
	auto started = Clock::now();
	const auto plan = package::plan_cook(project, settings.value(), {*target, true});
	const double planned = seconds(started);
	started = Clock::now();
	package::TextureReport report;
	const auto written = package::write_cooked_pack(plan, file, {}, &report);
	if (!written) {
		std::fprintf(stderr, "%s\n", written.error().message.c_str());
		return 1;
	}
	std::map<std::string, std::pair<std::size_t, std::uint64_t>> formats;
	for (const auto& e : written.value()) {
		if (!e.path.ends_with(".btex")) {
			continue;
		}
		std::ifstream in(file, std::ios::binary);
		std::uint8_t head[16]{};
		in.seekg(std::streamoff(e.offset)).read(reinterpret_cast<char*>(head), sizeof head);
		auto& f = formats[std::string(assets::to_string(assets::TextureUse(head[8]))) + " " + assets::to_string(assets::BlockFormat(head[12]))];
		++f.first;
		f.second += e.size;
	}
	std::printf("%s: planned in %.2f s, written in %.2f s; %zu textures (%zu from the cache), %.1f MiB of blocks; the pack %.1f MiB\n", std::string(word).c_str(), planned,
		seconds(started), report.textures, report.from_cache, double(report.bytes) / 1048576, double(fs::file_size(file)) / 1048576);
	for (const auto& [name, f] : formats) {
		std::printf("  %-16s %4zu textures %8.1f MiB\n", name.c_str(), f.first, double(f.second) / 1048576);
	}
	return 0;
}

int errors(const fs::path& folder, std::uint32_t side)
{
	std::printf("picture,use,format,width,height,bytes with mips,seconds,mean error of 255,dB,degrees\n");
	const unsigned threads = std::max(std::thread::hardware_concurrency(), 1u);
	std::vector<fs::path> files;
	for (const auto& e : fs::recursive_directory_iterator(folder)) {
		files.push_back(e.path());
	}
	std::sort(files.begin(), files.end());
	for (const auto& path : files) {
		const auto stem = path.stem().string();
		const auto end = stem.substr(std::min(stem.rfind('_'), stem.size() - 1) + 1);
		if (path.extension() != ".png" && path.extension() != ".jpg") {
			continue;
		}
		const bool color = end == "Color", normal = end == "Normal", mask = end == "Roughness";
		if (!color && !normal && !mask) {
			continue;
		}
		const auto use = color ? assets::TextureUse::Color : normal ? assets::TextureUse::Normal : assets::TextureUse::Mask;
		const auto read = [](const fs::path& file) {
			std::ifstream in(file, std::ios::binary);
			const std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(in), {}};
			return assets::import_image(bytes);
		};
		auto picture = read(path);
		if (!picture) {
			std::fprintf(stderr, "%s: %s\n", stem.c_str(), picture.error().message.c_str());
			return 1;
		}
		auto name = stem;
		if (mask) { // As a game has it, one picture: occlusion in red, roughness in green, metal in blue; without them 255 and 0.
			const auto material = stem.substr(0, stem.rfind('_'));
			auto& pixels = picture.value().pixels;
			for (const auto& [what, channel, without] : {std::tuple{"_AO", std::size_t{0}, std::uint8_t{255}}, {"_Metallic", std::size_t{2}, std::uint8_t{0}}}) {
				const auto file = path.parent_path() / (material + what + path.extension().string());
				std::vector<std::uint8_t> from;
				if (fs::exists(file)) {
					auto other = read(file);
					if (!other || other.value().pixels.size() != pixels.size()) {
						std::fprintf(stderr, "%s%s: it cannot be read, or is of another size than the roughness\n", material.c_str(), what);
						return 1;
					}
					from = std::move(other.value().pixels);
				}
				for (std::size_t i = 0; i < pixels.size(); i += 4) {
					pixels[i + channel] = from.empty() ? without : from[i];
				}
			}
			name = material + "_Occlusion_Roughness_Metallic";
		}
		const auto original = package::texture_levels(picture.value(), use, side).front();
		for (const auto& [target, compress] : {std::pair{package::TextureTarget::Astc, assets::TextureCompress::High}, {package::TextureTarget::Astc, assets::TextureCompress::Auto},
				 {package::TextureTarget::Astc, assets::TextureCompress::Small}, {package::TextureTarget::Bc, assets::TextureCompress::Auto}}) {
			const auto started = Clock::now();
			const auto made = package::encode_texture(original, use, target, compress, 0, threads);
			const double took = seconds(started);
			if (!made) {
				std::fprintf(stderr, "%s: %s\n", stem.c_str(), made.error().message.c_str());
				return 1;
			}
			const auto d = block_decode::compare(original, block_decode::decode(made.value()), use);
			std::printf("%s,%s,%s,%u,%u,%zu,%.2f,%.3f,%.2f,%.3f\n", name.c_str(), assets::to_string(use), assets::to_string(made.value().format), original.width, original.height,
				made.value().blocks.size(), took, d.error, d.psnr, d.degrees);
		}
	}
	return 0;
}

} // namespace

int main(int argc, char** argv)
{
	const std::string mode = argc > 1 ? argv[1] : "";
	if (mode == "--pack" && argc == 5) {
		return pack(argv[2], argv[3], argv[4]);
	}
	if (mode == "--errors" && (argc == 3 || argc == 4)) {
		return errors(argv[2], argc == 4 ? std::uint32_t(std::stoul(argv[3])) : 0);
	}
	std::fprintf(stderr, "texture_cook_report --pack <project> <file.pak> <astc|bc|none> | --errors <folder> [<longest side>]\n");
	return 2;
}
