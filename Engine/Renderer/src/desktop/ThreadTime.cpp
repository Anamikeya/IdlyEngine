#include "ThreadTime.hpp"
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <ctime>
#endif
namespace engine::renderer::detail {
double thread_seconds() {
#ifdef _WIN32
    FILETIME made{}, gone{}, kernel{}, user{};
    if (!GetThreadTimes(GetCurrentThread(), &made, &gone, &kernel, &user)) return 0;
    const auto ticks = [](const FILETIME &t) { return (static_cast<unsigned long long>(t.dwHighDateTime) << 32) | t.dwLowDateTime; };
    return static_cast<double>(ticks(kernel) + ticks(user)) * 1e-7;
#else
    timespec t{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    return static_cast<double>(t.tv_sec) + static_cast<double>(t.tv_nsec) * 1e-9;
#endif
}
}
