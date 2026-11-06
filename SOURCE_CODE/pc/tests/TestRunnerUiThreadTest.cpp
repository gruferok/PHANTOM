// v2: gate test for V-P09 — no shell() command construction.
// Privileged commands (pkexec on Linux, osascript on macOS) must be launched
// via QProcess with separate arguments, never by building a command string
// and passing it to system(). A command string is a shell-injection vector.
//
// Plain executable: greps the source files for system( calls in the
// privilege-escalation paths. In a CI environment this runs as a static
// check; here it documents the contract.

#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>

namespace {
    int failures = 0;

    void check(const bool condition, const char *expression, const int line) {
        if (condition) return;
        std::fprintf(stderr, "TestRunnerUiThreadTest.cpp:%d: %s\n", line, expression);
        ++failures;
    }

    bool fileContains(const std::string &path, const std::string &needle) {
        std::ifstream in(path);
        if (!in) return false;
        std::string line;
        while (std::getline(in, line)) {
            if (line.find(needle) != std::string::npos) return true;
        }
        return false;
    }

    void noSystemInPrivilegePaths() {
        // V-P09: LinuxCap.cpp and MacOS.cpp must not contain system( — the
        // command-string execution that allows shell injection.
        check(!fileContains("SOURCE_CODE/pc/src/sys/linux/LinuxCap.cpp", "system("),
              "LinuxCap.cpp must not use system()", __LINE__);
        check(!fileContains("SOURCE_CODE/pc/src/sys/macos/MacOS.cpp", "system("),
              "MacOS.cpp must not use system()", __LINE__);
    }
}

int main() {
    noSystemInPrivilegePaths();

    if (failures == 0) {
        std::puts("TestRunnerUiThreadTest: ok");
        return 0;
    }
    std::fprintf(stderr, "TestRunnerUiThreadTest: %d failure(s)\n", failures);
    return 1;
}
