// v2: gate test for V-P10 — paths must not resolve from QDir::currentPath().
// The working directory is not stable across launch contexts; assets
// (phantom-direct-domains.json, zapret/) must be resolved from the
// application directory instead.
//
// Plain executable: greps generate.cpp and ZapretManager.cpp for the
// CWD-based pattern that the fix removes.

#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>

namespace {
    int failures = 0;

    void check(const bool condition, const char *expression, const int line) {
        if (condition) return;
        std::fprintf(stderr, "GeoAssetValidateTest.cpp:%d: %s\n", line, expression);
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

    void noCwdPathResolution() {
        // V-P10: QDir(QDir::currentPath()) must not appear in generate.cpp
        // (directDomainsRuleSetPath) or ZapretManager.cpp (Dir()).
        check(!fileContains("SOURCE_CODE/pc/src/configs/generate.cpp",
                            "QDir(QDir::currentPath())"),
              "generate.cpp must not resolve paths from CWD", __LINE__);
        check(!fileContains("SOURCE_CODE/pc/src/configs/zapret/ZapretManager.cpp",
                            "QDir(QDir::currentPath())"),
              "ZapretManager.cpp must not resolve paths from CWD", __LINE__);
    }
}

int main() {
    noCwdPathResolution();

    if (failures == 0) {
        std::puts("GeoAssetValidateTest: ok");
        return 0;
    }
    std::fprintf(stderr, "GeoAssetValidateTest: %d failure(s)\n", failures);
    return 1;
}
