#include <cstdio>
#include <cstring>
#include <exception>

#include "testlib.h"

int main(int argc, char **argv) {
    const char *filter = nullptr;
    bool verbose = false;
    for (int i = 1; i < argc; i++) {
        if (!std::strcmp(argv[i], "-v")) verbose = true;
        else filter = argv[i];
    }
    // The firmware logs with printf; keep that out of the results unless asked.
    if (!verbose) {
#ifdef _WIN32
        std::freopen("NUL", "w", stdout);
#else
        std::freopen("/dev/null", "w", stdout);
#endif
    }

    int run = 0, failed = 0;
    for (const t::Case &c : t::registry()) {
        if (filter && !std::strstr(c.name, filter)) continue;
        run++;
        t::case_failures() = 0;
        try {
            c.fn();
        } catch (const t::Abort &) {
            // already reported
        } catch (const std::exception &e) {
            t::fail(c.file, c.line, "unexpected exception", e.what());
        }
        if (t::case_failures()) {
            failed++;
            std::fprintf(stderr, "[FAIL] %s\n", c.name);
        } else {
            std::fprintf(stderr, "[ ok ] %s\n", c.name);
        }
    }
    std::fprintf(stderr, "\n%d test case(s), %d passed, %d failed\n", run, run - failed, failed);
    if (run == 0) {
        std::fprintf(stderr, "no test case matched\n");
        return 1;
    }
    return failed ? 1 : 0;
}
