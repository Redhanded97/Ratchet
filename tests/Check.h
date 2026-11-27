#pragma once

// Minimal test support: CHECK() works in Release builds, unlike assert().
// Each tests/test_*.cpp is its own executable; return ratchet_test::failures() from main().

#include <cstdio>

namespace ratchet_test
{

inline int& failures()
{
    static int count = 0;
    return count;
}

} // namespace ratchet_test

#define CHECK(condition) \
    do { \
        if (! (condition)) { \
            std::printf ("FAIL %s:%d  %s\n", __FILE__, __LINE__, #condition); \
            ++ratchet_test::failures(); \
        } \
    } while (false)
