#ifndef _TESTS_CHECK_H_
#define _TESTS_CHECK_H_

// A minimal check counter for the test programs (the build is Release: assert() is compiled out)

#include <cstdio>
#include <string>

namespace check
{
    inline int passed = 0;
    inline int failed = 0;
    // Failures past this many are counted, not printed
    inline int print_limit = 30;

    inline void Report(bool ok, const char* file, int line, const std::string& what)
    {
        if (ok)
        {
            ++passed;
            return;
        }
        if (failed < print_limit)
        {
            std::printf("FAIL %s:%d: %s\n", file, line, what.c_str());
        }
        ++failed;
    }

    template <class A, class B> void Equal(const A& actual, const B& expected, const char* file, int line, const char* what)
    {
        const bool ok = actual == expected;
        Report(ok, file, line,
               ok ? std::string() : std::string(what) + ": " + std::to_string(actual) + " vs " + std::to_string(expected));
    }
}

#define CHECK(condition) check::Report(static_cast<bool>(condition), __FILE__, __LINE__, #condition)
#define CHECK_MSG(condition, message) check::Report(static_cast<bool>(condition), __FILE__, __LINE__, (message))
// Each side evaluated once (the routines change the lists they're given)
#define CHECK_EQ(actual, expected) check::Equal((actual), (expected), __FILE__, __LINE__, #actual " == " #expected)

#endif // _TESTS_CHECK_H_
