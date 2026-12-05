// Minimal self-contained test harness (no external dependency).
//
//   TEST_CASE("name") { CHECK(x); CHECK_EQ(a, b); REQUIRE(ptr); }
//
// CHECK* records a failure and continues; REQUIRE* aborts the current case.
// Run `ds4_tests [-v] [substring]`: the substring selects cases by name, -v
// keeps the firmware's own printf logging (stdout, muted by default). Results
// go to stderr.

#pragma once

#include <cstdint>
#include <cstdio>
#include <sstream>
#include <string>
#include <type_traits>
#include <vector>

namespace t {

struct Case {
    const char *name;
    void (*fn)();
    const char *file;
    int line;
};

inline std::vector<Case> &registry() {
    static std::vector<Case> r;
    return r;
}

struct Registrar {
    Registrar(const char *name, void (*fn)(), const char *file, int line) {
        registry().push_back({name, fn, file, line});
    }
};

struct Abort {};

inline int &case_failures() {
    static int n = 0;
    return n;
}

template <class T>
std::string show(const T &v) {
    std::ostringstream o;
    if constexpr (std::is_enum_v<T>) {
        o << static_cast<long long>(v);
    } else if constexpr (std::is_same_v<T, bool>) {
        o << (v ? "true" : "false");
    } else if constexpr (std::is_integral_v<T>) {
        if constexpr (std::is_signed_v<T>) o << static_cast<long long>(v);
        else o << static_cast<unsigned long long>(v) << " (0x" << std::hex << static_cast<unsigned long long>(v) << ")";
    } else {
        o << v;
    }
    return o.str();
}

inline void fail(const char *file, int line, const std::string &expr, const std::string &detail) {
    case_failures()++;
    std::fprintf(stderr, "    %s:%d: FAILED: %s%s%s\n", file, line, expr.c_str(),
                detail.empty() ? "" : "\n      with: ", detail.c_str());
}

} // namespace t

#define T_CAT2(a, b) a##b
#define T_CAT(a, b) T_CAT2(a, b)
#define T_CASE_IMPL(fn, name)                                                  \
    static void fn();                                                          \
    static t::Registrar T_CAT(fn, _reg)(name, fn, __FILE__, __LINE__);        \
    static void fn()
#define TEST_CASE(name) T_CASE_IMPL(T_CAT(t_case_, __LINE__), name)

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) t::fail(__FILE__, __LINE__, #cond, "");                   \
    } while (0)

#define REQUIRE(cond)                                                          \
    do {                                                                       \
        if (!(cond)) {                                                         \
            t::fail(__FILE__, __LINE__, #cond, "");                            \
            throw t::Abort{};                                                  \
        }                                                                      \
    } while (0)

#define T_CMP(a, op, b, abort)                                                 \
    do {                                                                       \
        const auto &t_a_ = (a);                                                \
        const auto &t_b_ = (b);                                                \
        if (!(t_a_ op t_b_)) {                                                 \
            t::fail(__FILE__, __LINE__, #a " " #op " " #b,                     \
                    t::show(t_a_) + " " #op " " + t::show(t_b_));              \
            if (abort) throw t::Abort{};                                       \
        }                                                                      \
    } while (0)

#define CHECK_EQ(a, b) T_CMP(a, ==, b, false)
#define CHECK_NE(a, b) T_CMP(a, !=, b, false)
#define CHECK_LT(a, b) T_CMP(a, <, b, false)
#define CHECK_LE(a, b) T_CMP(a, <=, b, false)
#define CHECK_GE(a, b) T_CMP(a, >=, b, false)
#define CHECK_GT(a, b) T_CMP(a, >, b, false)
#define REQUIRE_EQ(a, b) T_CMP(a, ==, b, true)
