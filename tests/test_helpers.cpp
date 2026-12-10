// SPDX-License-Identifier: MIT
// test_helpers.cpp: Unit tests for pure helper functions (Utf8, UpdateChecker).
#ifndef SHELLTHUMBS_ENABLE_UPDATE_CHECK
#define SHELLTHUMBS_ENABLE_UPDATE_CHECK
#endif

#include "../src/app/Utf8.hpp"
#include "../src/app/services/UpdateChecker.hpp"

#include <iostream>

using namespace ShellThumbs::App;

static int g_failures = 0;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            std::cerr << "  [FAIL] " << __FILE__ << ":" << __LINE__ << ": " << #cond << "\n";                          \
            ++g_failures;                                                                                              \
        }                                                                                                              \
    } while (0)

int main() {
    // 1. Utf8FromWide / WideFromUtf8 / StringToLower
    CHECK(Utf8FromWide(L"") == "");
    CHECK(WideFromUtf8("") == L"");
    CHECK(Utf8FromWide(L"ShellThumbs") == "ShellThumbs");
    CHECK(WideFromUtf8("ShellThumbs") == L"ShellThumbs");
    CHECK(StringToLower("HeLLo.SVG") == "hello.svg");

    // 2. IsSafeGitHubReleaseUrl & IsSafeGitHubDownloadUrl
    CHECK(IsSafeGitHubReleaseUrl("https://github.com/jishnu-kv/ShellThumbs/releases/tag/v1.0.0"));
    CHECK(!IsSafeGitHubReleaseUrl("https://evil.example.com/ShellThumbs"));
    CHECK(!IsSafeGitHubReleaseUrl("http://github.com/jishnu-kv/ShellThumbs/releases"));
    CHECK(IsSafeGitHubDownloadUrl("https://github.com/jishnu-kv/ShellThumbs/releases/download/v1.0.0/ShellThumbs.exe"));
    CHECK(IsSafeGitHubDownloadUrl(
        "https://objects.githubusercontent.com/github-production-release-asset-123/ShellThumbs.exe"));
    CHECK(!IsSafeGitHubDownloadUrl("https://evil.example.com/ShellThumbs.exe"));
    CHECK(!GetPendingUpdatesDir().empty());

    // 3. ParseVersionParts & IsNewerVersion
    CHECK(IsNewerVersion("v1.2.0", "1.1.9"));
    CHECK(IsNewerVersion("1.0.0.1", "1.0.0"));
    CHECK(IsNewerVersion("1.2.0", "1.2.0-beta.1"));
    CHECK(!IsNewerVersion("1.2.0-beta.1", "1.2.0"));
    CHECK(!IsNewerVersion("1.0.0", "1.0.0"));

    if (g_failures > 0) {
        std::cerr << "[FAIL] Helper unit tests had " << g_failures << " failure(s).\n";
        return 1;
    }

    std::cout << "[PASS] All helper unit tests passed.\n";
    return 0;
}
