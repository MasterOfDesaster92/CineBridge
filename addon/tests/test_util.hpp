#pragma once
#include <cstdio>
#include <vector>

namespace cinebridge::test {
struct Case { const char* name; void (*fn)(); };
inline std::vector<Case>& registry() { static std::vector<Case> r; return r; }
inline int& failures() { static int f = 0; return f; }
struct Registrar { Registrar(const char* n, void (*f)()) { registry().push_back({n, f}); } };
}  // namespace cinebridge::test

#define TEST(name) \
    static void name(); \
    static ::cinebridge::test::Registrar reg_##name(#name, &name); \
    static void name()

#define CHECK(cond) \
    do { if (!(cond)) { std::printf("  %s:%d: CHECK(%s) fehlgeschlagen\n", __FILE__, __LINE__, #cond); ++::cinebridge::test::failures(); } } while (0)
