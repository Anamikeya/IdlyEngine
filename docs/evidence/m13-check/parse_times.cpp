// What parsing takes: a few hundred lines, 256 KB and 1 MB of the repository's own scripts. Built and run by probe.cmd.
#include <engine/scripting/lua_syntax.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

int main(int, char** argv)
{
	namespace fs = std::filesystem;
	std::vector<fs::path> files;
	for (const char* folder : {"Samples", "Templates"})
		for (const auto& entry : fs::recursive_directory_iterator(fs::path(argv[1]) / folder))
			if (entry.path().extension() == ".lua") files.push_back(entry.path());
	std::sort(files.begin(), files.end());
	std::string all;
	for (const fs::path& file : files) {
		std::ifstream in(file, std::ios::binary);
		all += "do " + std::string(std::istreambuf_iterator<char>(in), {}) + "\nend\n";
	}
	std::string text;
	while (std::count(text.begin(), text.end(), '\n') < 500) text += all;
	const auto time = [](const char* name, const std::string& script) {
		std::vector<double> ms;
		for (int i = 0; i < 101; ++i) {
			const auto begin = std::chrono::steady_clock::now();
			const auto parsed = engine::scripting::syntax::parse(script, {std::size_t{1} << 21});
			const std::chrono::duration<double, std::milli> took = std::chrono::steady_clock::now() - begin;
			if (!parsed) std::printf("%s\n", parsed.problem.message().c_str());
			ms.push_back(took.count());
		}
		std::sort(ms.begin(), ms.end());
		std::printf("%-8s %8zu bytes %6lld lines: median %7.3f ms, least %7.3f, most %7.3f (101 runs)\n", name, script.size(),
			static_cast<long long>(std::count(script.begin(), script.end(), '\n')), ms[50], ms.front(), ms.back());
	};
	time("lines", text);
	for (const std::size_t size : {std::size_t{256} << 10, std::size_t{1} << 20}) {
		std::string large;
		while (large.size() + all.size() <= size) large += all;
		time(size == (256u << 10) ? "256 KB" : "1 MB", large);
	}
}
