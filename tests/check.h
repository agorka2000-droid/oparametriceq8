#pragma once
#include <cstdio>
#include <string>

inline int g_failures = 0;

inline void Check(bool ok, const std::string& what)
{
    std::printf("[%s] %s\n", ok ? " OK " : "FAIL", what.c_str());
    if (!ok) ++g_failures;
}

template <class... A>
std::string Fmt(const char* f, A... a)
{
    char b[256];
    std::snprintf(b, sizeof b, f, a...);
    return b;
}

inline int Finish()
{
    std::printf("%s: %d failure(s)\n", g_failures ? "FAILED" : "PASSED", g_failures);
    return g_failures ? 1 : 0;
}
