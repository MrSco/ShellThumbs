// SPDX-License-Identifier: MIT
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <shellapi.h>
#include <objbase.h>
#include <exception>
#include <string>
#include <vector>

#include "FormatRegistry.h"
#include "NativeRegistryService.h"
#include "UpdateChecker.hpp"

int RunShellThumbsApp(HINSTANCE hInstance, int nCmdShow);

namespace {
/// Builds the full list of `FormatItemState` entries with current HKCU registration state for CLI operations.
std::vector<ShellThumbs::FormatItemState> BuildFormatStatesForCli() {
    std::vector<ShellThumbs::FormatItemState> out;
    auto guidToStr = [](const GUID& g) -> std::wstring {
        wchar_t buf[40]{};
        StringFromGUID2(g, buf, ARRAYSIZE(buf));
        return std::wstring(buf);
    };
    for (const auto& d : ShellThumbs::FormatRegistry::GetAllFormats()) {
        ShellThumbs::FormatItemState st{};
        st.extension = d.extension;
        st.displayName = d.displayName;
        st.supportsThumbnail = (d.clsidThumbnail != CLSID_NULL);
        st.supportsPreview = (d.clsidPreview != CLSID_NULL);
        st.thumbnailClsid = st.supportsThumbnail ? guidToStr(d.clsidThumbnail) : L"";
        st.previewClsid = st.supportsPreview ? guidToStr(d.clsidPreview) : L"";
        ShellThumbs::NativeRegistryService::RefreshFormatState(st);
        out.push_back(std::move(st));
    }
    return out;
}

/// Parses and executes headless CLI flags (`--install-all`, `--uninstall-all`, `--purge-cache`, `--restart-explorer`,
/// `--export`, `--import`).
bool TryHandleCliArgs(int& outExitCode) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv || argc <= 1) {
        if (argv) LocalFree(argv);
        return false;
    }

    bool quiet = false;
    bool installAll = false;
    bool uninstallAll = false;
    bool purgeCache = false;
    bool restartExplorer = false;
    std::wstring exportPath;
    std::wstring importPath;
    std::wstring replaceSourceExe;
    std::wstring applyUpdateTarget;
    DWORD applyUpdateParentPid = 0;
    bool updatedRelaunch = false;
    bool anyAction = false;

    for (int i = 1; i < argc; ++i) {
        std::wstring arg = argv[i];
        if (_wcsicmp(arg.c_str(), L"--quiet") == 0 || _wcsicmp(arg.c_str(), L"--silent") == 0 ||
            _wcsicmp(arg.c_str(), L"-q") == 0) {
            quiet = true;
        } else if (_wcsicmp(arg.c_str(), L"--install-all") == 0) {
            installAll = true;
            anyAction = true;
        } else if (_wcsicmp(arg.c_str(), L"--uninstall-all") == 0) {
            uninstallAll = true;
            anyAction = true;
        } else if (_wcsicmp(arg.c_str(), L"--purge-cache") == 0) {
            purgeCache = true;
            anyAction = true;
        } else if (_wcsicmp(arg.c_str(), L"--restart-explorer") == 0) {
            restartExplorer = true;
            anyAction = true;
        } else if (_wcsicmp(arg.c_str(), L"--export") == 0 && i + 1 < argc) {
            exportPath = argv[++i];
            anyAction = true;
        } else if (_wcsicmp(arg.c_str(), L"--import") == 0 && i + 1 < argc) {
            importPath = argv[++i];
            anyAction = true;
        } else if (_wcsicmp(arg.c_str(), L"--replace-with") == 0 && i + 3 < argc) {
            replaceSourceExe = argv[++i];
            applyUpdateTarget = argv[++i];
            applyUpdateParentPid = wcstoul(argv[++i], nullptr, 10);
        } else if (_wcsicmp(arg.c_str(), L"--apply-update") == 0 && i + 2 < argc) {
            applyUpdateTarget = argv[++i];
            applyUpdateParentPid = wcstoul(argv[++i], nullptr, 10);
        } else if (_wcsicmp(arg.c_str(), L"--updated") == 0) {
            updatedRelaunch = true;
        }
    }
    LocalFree(argv);

#ifdef SHELLTHUMBS_ENABLE_UPDATE_CHECK
    if (!applyUpdateTarget.empty()) {
        std::wstring src = replaceSourceExe;
        if (src.empty()) {
            wchar_t selfPath[MAX_PATH]{};
            GetModuleFileNameW(nullptr, selfPath, ARRAYSIZE(selfPath));
            src = selfPath;
        }
        outExitCode = ShellThumbs::App::ApplyUpdateStage2(src, applyUpdateTarget, applyUpdateParentPid) ? 0 : 1;
        return true;
    }
    if (updatedRelaunch) {
        ShellThumbs::App::CleanupPendingUpdates();
        (void)ShellThumbs::NativeRegistryService::GetTargetDllPath();
    }
#endif

    if (!anyAction) return false;

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    bool ok = true;
    auto formats = BuildFormatStatesForCli();

    if (installAll) {
        ShellThumbs::NativeRegistryService::InstallAllFormats(formats);
    }
    if (uninstallAll) {
        ShellThumbs::NativeRegistryService::UninstallAllFormats(formats);
    }
    if (!importPath.empty()) {
        if (!ShellThumbs::NativeRegistryService::ImportSettingsFromFile(importPath)) ok = false;
    }
    if (!exportPath.empty()) {
        if (!ShellThumbs::NativeRegistryService::ExportSettingsToFile(exportPath)) ok = false;
    }
    if (purgeCache) {
        ShellThumbs::NativeRegistryService::PurgeThumbnailCache();
    }
    if (restartExplorer) {
        ShellThumbs::NativeRegistryService::RestartExplorer();
    }
    CoUninitialize();

    if (!quiet && !ok) {
        MessageBoxW(nullptr, L"One or more ShellThumbs CLI operations failed.", L"ShellThumbs", MB_OK | MB_ICONERROR);
    }
    outExitCode = ok ? 0 : 1;
    return true;
}
} // namespace

/// Application entry point with CLI automation support, single-instance guard, and top-level exception safety.
int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE, LPSTR, int nCmdShow) {
    int cliExit = 0;
    if (TryHandleCliArgs(cliExit)) {
        return cliExit;
    }
    HANDLE hMutex = CreateMutexW(nullptr, FALSE, L"Local\\ShellThumbs_SingleInstance_Mutex");
    if (hMutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND hExisting = FindWindowW(nullptr, L"ShellThumbs");
        if (hExisting) {
            ShowWindow(hExisting, SW_RESTORE);
            SetForegroundWindow(hExisting);
        }
        CloseHandle(hMutex);
        return 0;
    }

    int exitCode = 1;
    try {
        exitCode = RunShellThumbsApp(hInstance, nCmdShow);
    } catch (const std::exception& ex) {
        OutputDebugStringA(ex.what());
        MessageBoxA(nullptr, ex.what(), "ShellThumbs Error", MB_OK | MB_ICONERROR);
    } catch (...) {
        OutputDebugStringW(L"ShellThumbs: unhandled exception in WinMain\n");
        MessageBoxW(nullptr, L"An unexpected error occurred.", L"ShellThumbs Error", MB_OK | MB_ICONERROR);
    }

    if (hMutex) CloseHandle(hMutex);
    return exitCode;
}
