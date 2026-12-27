// The least stack each way of nesting needs at the depth limit: runs itself with 64 KB, 128 KB... until it does not crash.
// The crashes are meant; they show no dialog. Built and run by probe.cmd.
#include <engine/scripting/lua_syntax.h>
#include <process.h>
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <string>
struct Shape { const char *before, *open; };
const Shape shapes[] = {{"x=", "("}, {"x=", "{"}, {"x=", "{["}, {"x=", "a["}, {"", "f("}, {"", "f{"}, {"", "a:f("}, {"x=", "not "}, {"x=", "1^"}, {"", "do "},
	{"", "while x do "}, {"", "repeat "}, {"", "for i=1,2 do "}, {"", "for i in x do "}, {"", "if x then "}, {"", "if x then else "}, {"", "function f() "},
	{"", "local function f() "}, {"", "return function() "}, {"", "f(function() "}, {"", "x={function() "}, {"x=", "(1+"},
	// Different ones in turn.
	{"", "f{function() "}, {"", "f{function() local function f() "}, {"x=", "f{f("}, {"", "f{function() return f("}, {"", "a:f(function() local function f() "}};
unsigned __stdcall run(void* p) {
	std::string text = static_cast<Shape*>(p)->before;
	for (int i = 0; i < 1000; ++i) text += static_cast<Shape*>(p)->open;
	return engine::scripting::syntax::parse(text).problem.reason == engine::scripting::syntax::NotAnalysed::Reason::TooDeep ? 0 : 9;
}
int main(int argc, char** argv) {
	SetErrorMode(SEM_NOGPFAULTERRORBOX | SEM_FAILCRITICALERRORS);
	if (argc == 3) {
		Shape shape = shapes[atoi(argv[1])];
		HANDLE t = reinterpret_cast<HANDLE>(_beginthreadex(nullptr, unsigned(atoi(argv[2])) * 1024, run, &shape, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr));
		WaitForSingleObject(t, INFINITE);
		DWORD code = 1;
		GetExitCodeThread(t, &code);
		return int(code);
	}
	for (int i = 0; i < int(std::size(shapes)); ++i) {
		int kb = 64;
		for (; kb < 4096; kb += 64) {
			char n[16], k[16];
			snprintf(n, 16, "%d", i); snprintf(k, 16, "%d", kb);
			if (_spawnl(_P_WAIT, argv[0], argv[0], n, k, nullptr) == 0) break;
		}
		printf("%-36s %d KB\n", (std::string(shapes[i].before) + shapes[i].open).c_str(), kb);
	}
}
