#include "test.h"

int gChecks = 0, gFailures = 0;

int main() {
    int tests = 0;
    for (TestCase* t = TestCase::head(); t; t = t->next, ++tests) t->fn();
    std::printf("%d tests, %d checks, %d failures\n", tests, gChecks, gFailures);
    return gFailures ? 1 : 0;
}
