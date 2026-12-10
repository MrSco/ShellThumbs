// SPDX-License-Identifier: MIT
// Automated unit tests for src/common/ and src/app/ (FormatRegistry, FormatMeta, NativeRegistryService,
// PlatformService).
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <winrt/base.h>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <string>

#include "CodeExtensions.h"
#include "FormatMeta.hpp"
#include "FormatRegistry.h"
#include "Localization.hpp"
#include "NativeRegistryService.h"
#include "PlatformService.hpp"
#include "Utf8.hpp"

using namespace ShellThumbs;
using namespace ShellThumbs::App;

static int g_failures = 0;

#define EXPECT_TRUE(cond)                                                                                              \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            std::printf("  [FAIL] %s:%d: %s\n", __FILE__, __LINE__, #cond);                                            \
            ++g_failures;                                                                                              \
        }                                                                                                              \
    } while (0)

#define EXPECT_EQ(a, b)                                                                                                \
    do {                                                                                                               \
        const auto& _val_a = (a);                                                                                      \
        const auto& _val_b = (b);                                                                                      \
        if (_val_a != _val_b) {                                                                                        \
            std::cerr << "  [FAIL] " << __FILE__ << ":" << __LINE__ << ": " << #a << " (" << _val_a << ") != " << #b   \
                      << " (" << _val_b << ")\n";                                                                      \
            ++g_failures;                                                                                              \
        }                                                                                                              \
    } while (0)

static void TestFormatRegistryAndCodeExtensions() {
    std::printf("[Test] FormatRegistry & CodeExtensions...\n");
    const auto& formats = FormatRegistry::GetAllFormats();
    EXPECT_EQ(formats.size(), static_cast<size_t>(171));

    std::set<std::wstring> seenExts;
    for (const auto& fmt : formats) {
        EXPECT_TRUE(fmt.extension != nullptr && fmt.extension[0] == L'.');
        EXPECT_TRUE(fmt.displayName != nullptr && fmt.displayName[0] != L'\0');
        EXPECT_TRUE(!InlineIsEqualGUID(fmt.clsidThumbnail, CLSID_NULL) ||
                    !InlineIsEqualGUID(fmt.clsidPreview, CLSID_NULL));
        EXPECT_TRUE(seenExts.insert(fmt.extension).second);
    }

    EXPECT_TRUE(FormatRegistry::FindByExtension(L".svg") != nullptr);
    EXPECT_TRUE(FormatRegistry::FindByExtension(L".py") != nullptr);
    EXPECT_TRUE(FormatRegistry::FindByExtension(L".nonexistent_xyz_999") == nullptr);

    const size_t codeCount = std::size(s_codeExtensions);
    EXPECT_EQ(codeCount, static_cast<size_t>(636));
    const size_t groupSum = GetCodeGroupCount(CodeGroup::Programming) + GetCodeGroupCount(CodeGroup::ShellScripts) +
                            GetCodeGroupCount(CodeGroup::ConfigData);
    EXPECT_EQ(groupSum, codeCount);
}

static void TestFormatMeta() {
    std::printf("[Test] FormatMeta coverage...\n");
    for (const auto& fmt : FormatRegistry::GetAllFormats()) {
        const auto meta = GetFormatMeta(fmt.extension, fmt.displayName);
        EXPECT_TRUE(!meta.displayName.empty());
        EXPECT_TRUE(!meta.description.empty());
    }
}

static void TestNativeRegistryAndPlatformService() {
    std::printf("[Test] NativeRegistryService & PlatformService (isolated HKCU + temp dir)...\n");
    const wchar_t* testRootKey = L"Software\\ShellThumbs_Test";
    const wchar_t* testSettingsKey = L"Software\\ShellThumbs_Test\\Settings";
    RegDeleteTreeW(HKEY_CURRENT_USER, testRootKey);
    NativeRegistryService::SetSettingsSubkeyForTest(testSettingsKey);

    std::printf("  step 1: reg write\n");
    NativeRegistryService::SetSettingInt(L"SvgMaxFileSizeMB", 17);
    EXPECT_EQ(NativeRegistryService::GetSettingInt(L"SvgMaxFileSizeMB", 3), 17);
    NativeRegistryService::SetSettingString(L"ExcludedFolders", L"C:\\Temp\\A|C:\\Temp\\B");
    EXPECT_TRUE(NativeRegistryService::GetSettingString(L"ExcludedFolders", L"") == L"C:\\Temp\\A|C:\\Temp\\B");

    std::filesystem::path tempDir = std::filesystem::temp_directory_path() / L"ShellThumbs_AppTest";
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);

    const std::string tempDirU8 = Utf8FromWide(tempDir.wstring());
    std::printf("  step 2: export\n");
    EXPECT_TRUE(PlatformService::ExportBackupToDir(tempDirU8));

    std::printf("  step 3: inspect\n");
    BackupFileInfo info = PlatformService::InspectBackupFile(tempDirU8);
    EXPECT_TRUE(info.exists);
    EXPECT_EQ(info.filenameText, std::string("ShellThumbs-settings.json"));

    std::printf("  step 4: reset\n");
    NativeRegistryService::ResetAllSettings();
    EXPECT_EQ(NativeRegistryService::GetSettingInt(L"SvgMaxFileSizeMB", 3), 3);

    std::printf("  step 5: import\n");
    EXPECT_TRUE(PlatformService::ImportBackupFromDir(tempDirU8));
    EXPECT_EQ(NativeRegistryService::GetSettingInt(L"SvgMaxFileSizeMB", 3), 17);
    EXPECT_TRUE(NativeRegistryService::GetSettingString(L"ExcludedFolders", L"") == L"C:\\Temp\\A|C:\\Temp\\B");
    std::printf("  step 6: cleanup\n");

    NativeRegistryService::SetSettingsSubkeyForTest(nullptr);
    RegDeleteTreeW(HKEY_CURRENT_USER, testRootKey);
    std::filesystem::remove_all(tempDir, ec);
}

void TestLocalization() {
    std::printf("[4/4] Testing Localization (en-US.json)...\n");
    std::ifstream ifs("src/assets/locales/en-US.json", std::ios::binary);
    EXPECT_TRUE(ifs.is_open());
    std::string content((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    EXPECT_TRUE(Loc::LoadFromJson(content));
    EXPECT_TRUE(Loc::Count() > 100);
    EXPECT_EQ(Loc::Tr("nav.formats", "fallback"), std::string("Formats"));
    EXPECT_EQ(Loc::Tr("missing.key", "fallback_val"), std::string("fallback_val"));
    EXPECT_EQ(Loc::Fmt("formats.conflict.title_singular", "{} Handler Conflict Detected", 1),
              std::string("1 Handler Conflict Detected"));

    // Verify malformed format string falls back cleanly without throwing
    EXPECT_TRUE(Loc::LoadFromJson(R"({"bad.fmt":"Hello {0} {99}"})"));
    EXPECT_EQ(Loc::Fmt("bad.fmt", "Hello {}", "World"), std::string("Hello World"));
    Loc::Clear();
}

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    winrt::init_apartment();

    TestFormatRegistryAndCodeExtensions();
    TestFormatMeta();
    TestNativeRegistryAndPlatformService();
    TestLocalization();

    if (g_failures == 0) {
        std::printf("All app unit tests passed!\n");
        return 0;
    }
    std::printf("%d app unit test assertion(s) failed.\n", g_failures);
    return 1;
}
