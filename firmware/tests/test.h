// Minimal test harness.
#pragma once
#include <cstdio>
#include <cstring>

struct TestCase {
    void (*fn)();
    TestCase* next;
    static TestCase*& head() {
        static TestCase* h = nullptr;
        return h;
    }
    explicit TestCase(void (*f)()) : fn(f), next(head()) { head() = this; }
};

extern int gChecks, gFailures;

#define TEST(name)                        \
    static void name();                   \
    static TestCase name##_case(name);    \
    static void name()
#define CHECK(cond)                                                      \
    do {                                                                 \
        ++gChecks;                                                       \
        if (!(cond)) {                                                   \
            ++gFailures;                                                 \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);  \
        }                                                                \
    } while (0)
#define CHECK_STR(a, b) CHECK(std::strcmp((a), (b)) == 0)
