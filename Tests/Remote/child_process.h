#pragma once
// Runs a console program as a child over pipes, for the MCP relay's tests (Milestone 10, slice 2): its stdin given whole
// and then closed, its stdout and stderr kept apart. CREATE_NO_WINDOW: no console window opens on the user's desktop.
// While it runs, `pump` is called every few milliseconds on the calling thread (the editor's end of the pipe, in-process);
// `pid`, when given, holds the child's process id by then.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
// windows.h's near and far would break the test framework's near(); small is one too.
#undef near
#undef far
#undef small

#include <chrono>
#include <cstdint>
#include <functional>
#include <string>
#include <thread>
#include <vector>

namespace engine::test {

struct ChildRun {
	DWORD exit_code = 0;
	std::uint32_t pid = 0;
	std::string out, err;
	bool started = false, timed_out = false;
};

inline ChildRun run_child(const std::wstring& program, const std::vector<std::wstring>& arguments, const std::string& input,
	const std::function<void()>& pump = {}, int timeout_ms = 60000, std::uint32_t* pid = nullptr)
{
	ChildRun run;
	SECURITY_ATTRIBUTES inherit{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
	HANDLE in_read = nullptr, in_write = nullptr, out_read = nullptr, out_write = nullptr, err_read = nullptr, err_write = nullptr;
	if (!CreatePipe(&in_read, &in_write, &inherit, 0) || !CreatePipe(&out_read, &out_write, &inherit, 0) || !CreatePipe(&err_read, &err_write, &inherit, 0)) return run;
	// The parent's ends stay out of the child.
	SetHandleInformation(in_write, HANDLE_FLAG_INHERIT, 0);
	SetHandleInformation(out_read, HANDLE_FLAG_INHERIT, 0);
	SetHandleInformation(err_read, HANDLE_FLAG_INHERIT, 0);
	std::wstring command = L"\"" + program + L"\"";
	for (const auto& argument : arguments) command += L" \"" + argument + L"\"";
	STARTUPINFOW startup{};
	startup.cb = sizeof(startup);
	startup.dwFlags = STARTF_USESTDHANDLES;
	startup.hStdInput = in_read;
	startup.hStdOutput = out_write;
	startup.hStdError = err_write;
	PROCESS_INFORMATION process{};
	run.started = CreateProcessW(program.c_str(), command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process) != FALSE;
	CloseHandle(in_read);
	CloseHandle(out_write);
	CloseHandle(err_write);
	if (!run.started) {
		CloseHandle(in_write);
		CloseHandle(out_read);
		CloseHandle(err_read);
		return run;
	}
	run.pid = process.dwProcessId;
	if (pid) *pid = run.pid;
	const auto drain = [](HANDLE from, std::string& into) {
		char buffer[4096];
		DWORD count = 0;
		while (ReadFile(from, buffer, sizeof(buffer), &count, nullptr) && count > 0) into.append(buffer, count);
	};
	std::thread out_thread(drain, out_read, std::ref(run.out));
	std::thread err_thread(drain, err_read, std::ref(run.err));
	std::thread in_thread([&] {
		DWORD written = 0;
		for (std::size_t at = 0; at < input.size(); at += written)
			if (!WriteFile(in_write, input.data() + at, DWORD(input.size() - at), &written, nullptr) || written == 0) break;
		CloseHandle(in_write);
	});
	const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
	while (WaitForSingleObject(process.hProcess, pump ? 2 : 50) == WAIT_TIMEOUT) {
		if (pump) pump();
		if (std::chrono::steady_clock::now() > deadline) {
			run.timed_out = true;
			TerminateProcess(process.hProcess, 99);
			WaitForSingleObject(process.hProcess, INFINITE);
			break;
		}
	}
	GetExitCodeProcess(process.hProcess, &run.exit_code);
	in_thread.join();
	out_thread.join();
	err_thread.join();
	CloseHandle(out_read);
	CloseHandle(err_read);
	CloseHandle(process.hThread);
	CloseHandle(process.hProcess);
	return run;
}

// A program left running while the test talks to it (Milestone 10, slice 3: the editor with --hidden --mcp). No console
// (CREATE_NO_WINDOW), its first ShowWindow told to hide (SW_HIDE), its output into a file. Ended by stop() or the
// destructor: TerminateProcess, so nothing of it waits on the desktop.
struct BackgroundChild {
	PROCESS_INFORMATION process{};
	bool started = false;
	BackgroundChild(const std::wstring& program, const std::vector<std::wstring>& arguments, const std::wstring& output_file)
	{
		SECURITY_ATTRIBUTES inherit{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
		HANDLE out = CreateFileW(output_file.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &inherit, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
		HANDLE in = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
		std::wstring command = L"\"" + program + L"\"";
		for (const auto& argument : arguments) command += L" \"" + argument + L"\"";
		STARTUPINFOW startup{};
		startup.cb = sizeof(startup);
		startup.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
		startup.wShowWindow = SW_HIDE;
		startup.hStdInput = in;
		startup.hStdOutput = out;
		startup.hStdError = out;
		started = out != INVALID_HANDLE_VALUE && in != INVALID_HANDLE_VALUE &&
			CreateProcessW(program.c_str(), command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process) != FALSE;
		if (out != INVALID_HANDLE_VALUE) CloseHandle(out);
		if (in != INVALID_HANDLE_VALUE) CloseHandle(in);
	}
	bool running() const { return started && WaitForSingleObject(process.hProcess, 0) == WAIT_TIMEOUT; }
	std::uint32_t pid() const { return process.dwProcessId; }
	void stop()
	{
		if (!started) return;
		if (running()) TerminateProcess(process.hProcess, 0);
		WaitForSingleObject(process.hProcess, 10000);
		CloseHandle(process.hThread);
		CloseHandle(process.hProcess);
		started = false;
	}
	~BackgroundChild() { stop(); }
	BackgroundChild(const BackgroundChild&) = delete;
	BackgroundChild& operator=(const BackgroundChild&) = delete;
};

// A console program that is asked and answers, a line each, as an MCP client talks to the relay (Milestone 13, slice 3d). No
// window; its stderr goes nowhere. Closing its stdin ends it; what does not end within 10 s is killed.
struct TalkingChild {
	PROCESS_INFORMATION process{};
	HANDLE to = nullptr, from = nullptr;
	bool started = false;
	std::string read;
	TalkingChild(const std::wstring& program, const std::vector<std::wstring>& arguments)
	{
		SECURITY_ATTRIBUTES inherit{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
		HANDLE in = nullptr, out = nullptr;
		if (!CreatePipe(&in, &to, &inherit, 0) || !CreatePipe(&from, &out, &inherit, 0)) return;
		SetHandleInformation(to, HANDLE_FLAG_INHERIT, 0);
		SetHandleInformation(from, HANDLE_FLAG_INHERIT, 0);
		HANDLE nowhere = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
		std::wstring command = L"\"" + program + L"\"";
		for (const auto& argument : arguments) command += L" \"" + argument + L"\"";
		STARTUPINFOW startup{};
		startup.cb = sizeof(startup);
		startup.dwFlags = STARTF_USESTDHANDLES;
		startup.hStdInput = in;
		startup.hStdOutput = out;
		startup.hStdError = nowhere;
		started = CreateProcessW(program.c_str(), command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process) != FALSE;
		for (const HANDLE handle : {in, out, nowhere}) CloseHandle(handle);
	}
	// The line it answers with; empty when it has ended or says nothing for `timeout_ms`.
	std::string ask(const std::string& line, int timeout_ms = 60000)
	{
		const std::string message = line + "\n";
		DWORD count = 0;
		if (!started || !WriteFile(to, message.data(), DWORD(message.size()), &count, nullptr)) return {};
		const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
		for (;;) {
			if (const auto end = read.find('\n'); end != std::string::npos) {
				std::string answer = read.substr(0, end);
				read.erase(0, end + 1);
				return answer;
			}
			DWORD waiting = 0;
			if (!PeekNamedPipe(from, nullptr, 0, nullptr, &waiting, nullptr) || std::chrono::steady_clock::now() > deadline) return {};
			if (!waiting) {
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
				continue;
			}
			char buffer[4096];
			if (!ReadFile(from, buffer, sizeof(buffer), &count, nullptr)) return {};
			read.append(buffer, count);
		}
	}
	~TalkingChild()
	{
		if (to) CloseHandle(to);
		if (started) {
			if (WaitForSingleObject(process.hProcess, 10000) == WAIT_TIMEOUT) TerminateProcess(process.hProcess, 99);
			CloseHandle(process.hThread);
			CloseHandle(process.hProcess);
		}
		if (from) CloseHandle(from);
	}
	TalkingChild(const TalkingChild&) = delete;
	TalkingChild& operator=(const TalkingChild&) = delete;
};

// The lines of a text, without their newlines; the last one only when it ended.
inline std::vector<std::string> lines_of(const std::string& text)
{
	std::vector<std::string> lines;
	std::size_t start = 0;
	for (std::size_t end; (end = text.find('\n', start)) != std::string::npos; start = end + 1) lines.push_back(text.substr(start, end - start));
	return lines;
}

} // namespace engine::test
