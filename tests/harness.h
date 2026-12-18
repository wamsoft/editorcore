// Minimal test harness (no external dependencies).
#pragma once
#include <cstdio>
#include <functional>
#include <sstream>
#include <string>
#include <vector>

namespace th {
struct Case {
    const char* name;
    std::function<void()> fn;
};
inline std::vector<Case>& registry() {
    static std::vector<Case> r;
    return r;
}
inline int& failures() {
    static int f = 0;
    return f;
}
struct Reg {
    Reg(const char* n, std::function<void()> f) { registry().push_back({n, std::move(f)}); }
};
inline std::string show(const std::string& s) {
    std::string o = "\"";
    for (unsigned char c : s) {
        if (c == '\n') o += "\\n";
        else if (c == '\r') o += "\\r";
        else if (c == '\t') o += "\\t";
        else if (c < 0x20) { char b[8]; std::snprintf(b, sizeof b, "\\x%02X", c); o += b; }
        else o += (char)c;
    }
    return o + "\"";
}
template <class T> std::string show(const T& v) { std::ostringstream os; os << v; return os.str(); }
template <class T> std::string show(const std::vector<T>& v) {
    std::string o = "[";
    for (size_t i = 0; i < v.size(); ++i) o += (i ? "," : "") + show(v[i]);
    return o + "]";
}
}  // namespace th

#define TH_CAT2(a, b) a##b
#define TH_CAT(a, b) TH_CAT2(a, b)
#define TEST(name) \
    static void name(); \
    static th::Reg TH_CAT(reg_, name)(#name, name); \
    static void name()

#define CHECK(cond) \
    do { if (!(cond)) { ++th::failures(); std::printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

#define CHECK_EQ(a, b) \
    do { auto _va = (a); auto _vb = (b); if (!(_va == _vb)) { ++th::failures(); \
        std::printf("  FAIL %s:%d: %s == %s\n    got %s\n    exp %s\n", __FILE__, __LINE__, #a, #b, \
                    th::show(_va).c_str(), th::show(_vb).c_str()); } } while (0)

#define REQUIRE(cond) \
    do { if (!(cond)) { ++th::failures(); std::printf("  FAIL %s:%d: %s (abort case)\n", __FILE__, __LINE__, #cond); return; } } while (0)
