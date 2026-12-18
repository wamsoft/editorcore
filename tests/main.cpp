#include <chrono>
#include <cstring>

#include "harness.h"

int main(int argc, char** argv) {
    const char* filter = argc > 1 ? argv[1] : nullptr;
    int ran = 0;
    for (auto& c : th::registry()) {
        if (filter && !std::strstr(c.name, filter)) continue;
        const int before = th::failures();
        const auto t0 = std::chrono::steady_clock::now();
        c.fn();
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        std::printf("%s %s (%.1f ms)\n", th::failures() == before ? "ok  " : "FAIL", c.name, ms);
        ++ran;
    }
    std::printf("\n%d cases, %d failed checks\n", ran, th::failures());
    return th::failures() ? 1 : 0;
}
