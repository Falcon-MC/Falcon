#pragma once

#if defined(_WIN32)
#include <windows.h>
#elif defined(__APPLE__)
#include <pthread.h>
#else
#include <pthread.h>
#include <cstring>
#include <limits.h>
#endif

namespace falcon {
    // names the calling thread; samplers and profilers show it instead of the raw tid
    // linux comm caps at 15 chars: a longer name fails silently and the thread stays unnamed
    inline void setCurrentThreadName(const char *name) {
#if defined(_WIN32)
        wchar_t wide[64] = {};
        for (size_t i = 0; i < 63 && name[i]; ++i)
            wide[i] = (wchar_t) name[i];
        SetThreadDescription(GetCurrentThread(), wide);
#elif defined(__APPLE__)
        pthread_setname_np(name);
#else
        pthread_setname_np(pthread_self(), name);
#endif
    }
}
