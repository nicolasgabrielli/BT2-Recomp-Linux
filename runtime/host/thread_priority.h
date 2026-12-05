// Threads that do optional work (the in-between pictures of 60 fps battles, the HD textures' loader) give
// way to the game's own threads when the processor is busy (docs/plans/ee/PERFORMANCE_PLAN.md, smaller
// processors): on a 4-core processor every thread of the port competes, and the game's speed must not
// depend on the enhancements. Called first on such a thread.
#pragma once
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

inline void giveWayToTheGame() {SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);}
#elif defined(__linux__)
#include <sys/resource.h>
#include <unistd.h>

// Linux shares the processor by weight rather than by priority: a nice value of 10 gives the thread about a tenth of
// a game thread's share while both want the processor, and all of it while the game's threads wait.
inline void giveWayToTheGame() {setpriority(PRIO_PROCESS,id_t(gettid()),10);}
#else
inline void giveWayToTheGame() {}
#endif
