#pragma once
// Native test checks. Unlike assert, LIBERAFX_CHECK is never compiled out: a Release build (/DNDEBUG, -DNDEBUG) still
// runs every call written inside a check and still fails the test on a false condition.
#include <cstdio>
#include <cstdlib>

namespace liberafx::test_check
{
[[noreturn]] inline void fail(const char* expression, const char* file, int line) noexcept
{
    std::fprintf(stderr, "%s(%d): check failed: %s\n", file, line, expression);
    std::fflush(stderr);
    std::abort();
}
} // namespace liberafx::test_check

#define LIBERAFX_CHECK(...) \
    ((__VA_ARGS__) ? static_cast<void>(0) : ::liberafx::test_check::fail(#__VA_ARGS__, __FILE__, __LINE__))
