#pragma once

// A deliberately tiny test framework (no external downloads needed, so the
// tests build the same way on every OS and in CI).

#include <functional>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

struct TestCase
{
    std::string name;
    std::function<void()> fn;
};

inline std::vector<TestCase>& testRegistry()
{
    static std::vector<TestCase> tests;
    return tests;
}

inline int& currentFailures()
{
    static int failures = 0;
    return failures;
}

struct TestRegistrar
{
    TestRegistrar(const std::string& name, std::function<void()> fn)
    {
        testRegistry().push_back({name, fn});
    }
};

#define TEST(name)                                                   \
    static void name();                                              \
    static TestRegistrar registrar_##name(#name, name);              \
    static void name()

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::cout << "    FAILED " << __FILE__ << ":" << __LINE__            \
                      << "  CHECK(" #cond ")" << std::endl;                      \
            currentFailures()++;                                                 \
        }                                                                        \
    } while (0)

#define CHECK_EQ(actual, expected)                                               \
    do {                                                                         \
        auto a_ = (actual);                                                      \
        auto e_ = (expected);                                                    \
        if (!(a_ == e_)) {                                                       \
            std::ostringstream os_;                                              \
            os_ << "    FAILED " << __FILE__ << ":" << __LINE__ << "  "          \
                << #actual << " == " << #expected << "\n      got:      "        \
                << a_ << "\n      expected: " << e_;                             \
            std::cout << os_.str() << std::endl;                                 \
            currentFailures()++;                                                 \
        }                                                                        \
    } while (0)

inline int runAllTests(int argc, char** argv)
{
    std::string filter = argc > 1 ? argv[1] : "";
    int failed_tests = 0, ran = 0;
    for (auto& t : testRegistry())
    {
        if (!filter.empty() && t.name.find(filter) == std::string::npos) continue;
        ran++;
        int before = currentFailures();
        try {
            t.fn();
        } catch (const std::exception& e) {
            std::cout << "    EXCEPTION " << e.what() << std::endl;
            currentFailures()++;
        }
        bool ok = currentFailures() == before;
        if (!ok) failed_tests++;
        std::cout << (ok ? "[  OK  ] " : "[ FAIL ] ") << t.name << std::endl;
    }
    std::cout << "\n" << (ran - failed_tests) << "/" << ran << " tests passed" << std::endl;
    return failed_tests == 0 ? 0 : 1;
}
