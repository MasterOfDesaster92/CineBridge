// Minimaler Test-Runner ohne Fremdabhängigkeiten.
#include "test_util.hpp"

#include <cstdio>

int main() {
    int failed = 0;
    for (auto& t : cinebridge::test::registry()) {
        int before = cinebridge::test::failures();
        t.fn();
        const bool ok = cinebridge::test::failures() == before;
        std::printf("[%s] %s\n", ok ? " OK " : "FAIL", t.name);
        if (!ok) ++failed;
    }
    std::printf("%zu Tests, %d fehlgeschlagen\n", cinebridge::test::registry().size(), failed);
    return failed == 0 ? 0 : 1;
}
