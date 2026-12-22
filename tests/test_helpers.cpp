// SPDX-License-Identifier: MIT
// test_helpers.cpp: Unit tests for pure helper functions (Utf8, UpdateChecker).
#ifndef SHELLTHUMBS_ENABLE_UPDATE_CHECK
#define SHELLTHUMBS_ENABLE_UPDATE_CHECK
#endif

#include "../src/app/Utf8.hpp"
#include "../src/app/services/UpdateChecker.hpp"
#include "../src/formats/markdown/layout/LocalImagePath.hpp"

#include <filesystem>
#include <fstream>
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
    CHECK(IsSafeGitHubReleaseUrl("https://github.com/MrSco/ShellThumbs/releases/tag/v1.0.0"));
    CHECK(!IsSafeGitHubReleaseUrl("https://evil.example.com/ShellThumbs"));
    CHECK(!IsSafeGitHubReleaseUrl("http://github.com/MrSco/ShellThumbs/releases"));
    CHECK(IsSafeGitHubDownloadUrl("https://github.com/MrSco/ShellThumbs/releases/download/v1.0.0/ShellThumbs.exe"));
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

    // 4. Pictures in a Markdown document: beside the document only, never a server, drive, device or pipe
    {
        namespace fs = std::filesystem;
        const fs::path dir = fs::temp_directory_path() / L"shellthumbs_md_test";
        fs::create_directories(dir / L"img");
        std::ofstream(dir / L"img" / L"a b.png") << "x";
        const std::wstring base = dir.wstring(), file = (dir / L"img" / L"a b.png").wstring();
        std::wstring slashed = file;
        for (wchar_t& c : slashed)
            if (c == L'\\') c = L'/';
        const std::wstring onServer = L"localhost/" + slashed.substr(0, 1) + L"$" + slashed.substr(2);
        CHECK(!ResolveLocalImagePath(base, L"img/a b.png").empty());
        CHECK(!ResolveLocalImagePath(base, L"./img/a%20b.png?raw=true").empty());
        CHECK(!ResolveLocalImagePath(base, L"/img/a b.png").empty());
        CHECK(ResolveLocalImagePath(L"", L"img/a b.png").empty());
        // Every one of these leads to a file that exists, or to a pipe.
        for (const std::wstring& bad :
             {file, slashed, L"file:///" + slashed, L"file://" + onServer, L"//" + onServer, L"\\\\" + onServer,
              L"/%5C" + onServer, L"%2F%2F" + onServer, L".///" + onServer, L"\\\\?\\" + file, L"\\\\.\\" + file,
              L"file:////" + onServer, std::wstring(L"//./pipe/lsass"), std::wstring(L"%5C%5C.%5Cpipe%5Clsass"),
              slashed.substr(0, 1) + L"%3A" + slashed.substr(2), std::wstring(L"img/a b.png:stream")}) {
            // Read as a name in the document's own folder is fine too: nothing is there.
            const std::wstring got = ResolveLocalImagePath(base, bad);
            CHECK(got.empty() || (got.starts_with(base + L"\\") && !fs::exists(got)));
        }
        fs::remove_all(dir);
    }

    if (g_failures > 0) {
        std::cerr << "[FAIL] Helper unit tests had " << g_failures << " failure(s).\n";
        return 1;
    }

    std::cout << "[PASS] All helper unit tests passed.\n";
    return 0;
}
