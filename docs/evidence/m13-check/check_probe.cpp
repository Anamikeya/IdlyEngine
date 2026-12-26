// What checking costs (slice 2b): `times <repo>` prints times, `stack` the least stack each way of nesting needs, by
// running itself with 64 KB, 128 KB... until it does not crash. The crashes are meant; they show no dialog. Built and run by
// check_probe.cmd.
#include <engine/scripting/lua_syntax.h>
#include <engine/scripting/script_check.h>
#define NOMINMAX
#include <process.h>
#include <windows.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <iterator>
#include <string>
#include <vector>
using engine::scripting::check::check_script;
using engine::scripting::syntax::parse;

struct Shape { const char *before, *open, *middle, *close, *after; };
const Shape shapes[] = {{"x=", "(", "1", ")", ""}, {"x=", "{", "1", "}", ""}, {"x=", "{[", "1", "]=2}", ""}, {"x=", "a[", "1", "]", ""}, {"", "f(", "", ")", ""},
	{"", "f{", "", "}", ""}, {"", "a:f(", "", ")", ""}, {"x=", "not ", "1", "", ""}, {"x=", "1^", "1", "", ""}, {"", "do ", "", " end", ""},
	{"", "while x do ", "", " end", ""}, {"", "repeat ", "", " until x", ""}, {"", "for i in x do ", "", " end", ""}, {"", "if x then ", "", " end", ""},
	{"", "local function f() ", "", " end", ""}, {"", "f(function() ", "", " end)", ""}, {"", "x={function() ", "", " end}", ""}, {"x=", "(1+", "1", ")", ""},
	{"", "f{function() local function f() ", "", " end end}", ""}, {"x=", "f{f(", "", ")}", ""}, {"x=", "f(", "", ").a.b", ""},
	// Chains: high without being nested.
	{"x=a", "", "", "+a", ""}, {"x=a", "", "", ".b", ""}, {"x=a", "", "", " and a", ""}, {"f", "", "", "()", ""}, {"f", "", "", ":m()", ""}, {"x=a", "", "", " .. a", ""}};
std::string text_of(const Shape& s, int times)
{
	std::string text = s.before;
	for (int i = 0; i < times; ++i) text += s.open;
	text += s.middle;
	for (int i = 0; i < times; ++i) text += s.close;
	return text + s.after;
}
unsigned __stdcall run(void* p) { return check_script(*static_cast<std::string*>(p)).not_analysed.empty() ? 0 : 9; }

int stack(int argc, char** argv)
{
	if (argc == 4) {
		std::string text;
		for (int times = 520; times > 0; --times) // The deepest that is read at all.
			if (parse(text = text_of(shapes[atoi(argv[2])], times))) break;
		static_cast<void>(check_script(""));
		HANDLE t = reinterpret_cast<HANDLE>(_beginthreadex(nullptr, unsigned(atoi(argv[3])) * 1024, run, &text, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr));
		WaitForSingleObject(t, INFINITE);
		DWORD code = 1;
		GetExitCodeThread(t, &code);
		return int(code);
	}
	int most = 0;
	for (int i = 0; i < int(std::size(shapes)); ++i) {
		int kb = 64;
		for (; kb < 4096; kb += 64) {
			char n[16], k[16];
			snprintf(n, 16, "%d", i);
			snprintf(k, 16, "%d", kb);
			if (_spawnl(_P_WAIT, argv[0], argv[0], "stack", n, k, nullptr) == 0) break;
		}
		most = std::max(most, kb);
		printf("%4d KB  %s\n", kb, text_of(shapes[i], 2).c_str());
	}
	printf("%4d KB at most\n", most);
	return 0;
}

std::string read(const std::string& path)
{
	std::ifstream in(path, std::ios::binary);
	return {std::istreambuf_iterator<char>(in), {}};
}
void time(const char* name, const std::string& text, const std::function<std::size_t(const std::string&)>& work, int runs = 101)
{
	std::vector<double> times;
	std::size_t found = 0;
	for (int i = 0; i < runs; ++i) {
		const auto start = std::chrono::steady_clock::now();
		found = work(text);
		times.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
	}
	std::sort(times.begin(), times.end());
	printf("%-46s %6d lines %7zu bytes  median %7.3f ms  most %7.3f ms  findings %zu\n", name, int(std::count(text.begin(), text.end(), '\n')), text.size(),
		times[times.size() / 2], times.back(), found);
}
int main(int argc, char** argv)
{
	SetErrorMode(SEM_NOGPFAULTERRORBOX | SEM_FAILCRITICALERRORS);
	if (argc > 1 && std::string(argv[1]) == "stack") return stack(argc, argv);
	const std::string repo = argv[2];
	const auto check = [](const std::string& t) { return check_script(t).findings.size(); };
	const auto only_parse = [](const std::string& t) { return parse(t) ? std::size_t(0) : std::size_t(1); };
	{
		const auto start = std::chrono::steady_clock::now();
		static_cast<void>(check_script(""));
		printf("the first check, which reads the stub file: %.3f ms\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
	}
	std::vector<std::string> scripts;
	for (const char* name : {"Samples/PhysicsShooter/Assets/Scripts/BonusZone", "Samples/PhysicsShooter/Assets/Scripts/Button", "Samples/PhysicsShooter/Assets/Scripts/Gate",
			 "Samples/PhysicsShooter/Assets/Scripts/Mover", "Samples/PhysicsShooter/Assets/Scripts/Pickup", "Templates/ThirdPerson/Project/Assets/Scripts/CharacterAnimation",
			 "Templates/ThirdPerson/Project/Assets/Scripts/Goal", "Tests/Scripting/unusual/values", "Tests/Scripting/unusual/closures"})
		scripts.push_back("do local function script()\n" + read(repo + "/" + name + ".lua") + "\nend end\n");
	const auto joined = [&](std::size_t size, int lines) {
		std::string text;
		for (std::size_t i = 0;; ++i) {
			const std::string& next = scripts[i % scripts.size()];
			if (text.size() + next.size() > size || std::count(text.begin(), text.end(), '\n') >= lines) return text;
			text += next;
		}
	};
	constexpr std::size_t limit = 256 * 1024;
	time("Gate.lua", read(repo + "/Samples/PhysicsShooter/Assets/Scripts/Gate.lua"), check);
	time("500 lines of scripts", joined(limit, 500), check);
	time("  parsing alone", joined(limit, 500), only_parse);
	time("scripts up to the size limit", joined(limit, 1 << 30), check);
	time("  parsing alone", joined(limit, 1 << 30), only_parse);
	// Texts at the limit made to be slow.
	const auto repeated = [&](std::string before, const std::string& part) {
		while (before.size() + part.size() <= limit) before += part;
		return before;
	};
	time("engine.game.wn() again and again", repeated("", "engine.game.wn()\n"), check, 11);
	time("a new wrong global on each line", [&] {
		std::string text;
		for (int i = 0; text.size() < limit - 30; ++i) text += "print(wrong" + std::to_string(i) + ")\n";
		return text;
	}(), check, 11);
	time("a new local function on each line", [&] {
		std::string text;
		for (int i = 0; text.size() < limit - 60; ++i) text += "do local function f" + std::to_string(i) + "(a) return a end end\n";
		return text;
	}(), check, 11);
	time("a new field of self on each line", [&] {
		std::string text = "local S = {}\nfunction S:tick()\n";
		for (int i = 0; text.size() < limit - 90; ++i) text += "self.f" + std::to_string(i) + " = self.g" + std::to_string(i) + "\n";
		return text + "end\nreturn S\n";
	}(), check, 11);
	time("types that go up a chain of assignments", [&] {
		std::string text = "local S = {}\nfunction S:tick()\n";
		for (int i = 9000; i > 0; --i) text += "self.f" + std::to_string(i) + " = self.f" + std::to_string(i - 1) + "\n";
		return text + "self.f0 = engine.find('a')\nend\nreturn S\n";
	}(), check, 11);
	return 0;
}
