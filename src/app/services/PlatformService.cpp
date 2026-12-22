// SPDX-License-Identifier: MIT
// PlatformService.cpp: Win32 dialogs, clipboard, URL launch, backup inspection, and diagnostics log I/O.
#include "PlatformService.hpp"

#include "NativeRegistryService.h"
#include "Utf8.hpp"

#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <filesystem>
#include <format>
#include <fstream>
#include <sstream>

namespace ShellThumbs::App {

namespace {

/// Formats a Win32 `SYSTEMTIME` into a human-readable 12-hour timestamp string.
std::string FormatLocalTime(const SYSTEMTIME& st) {
    int hour12 = st.wHour % 12;
    if (hour12 == 0) hour12 = 12;
    const char* ampm = (st.wHour >= 12) ? "PM" : "AM";
    return std::format("{:02}-{:02}-{:04} {}:{:02}:{:02} {}", st.wDay, st.wMonth, st.wYear, hour12, st.wMinute,
                       st.wSecond, ampm);
}

/// Returns the local computer name in UTF-8, falling back to "This PC" on failure.
std::string GetComputerNameUtf8() {
    wchar_t comp[MAX_COMPUTERNAME_LENGTH + 1]{};
    DWORD len = MAX_COMPUTERNAME_LENGTH + 1;
    if (GetComputerNameW(comp, &len)) return Utf8FromWide(comp);
    return "This PC";
}

/// Resolves `%USERPROFILE%\AppData\LocalLow\ShellThumbs\diagnostics.log`, where the sandboxed preview host can write.
std::optional<std::filesystem::path> GetDiagnosticsLogPath() {
    PWSTR base = nullptr;
    std::filesystem::path dir;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppDataLow, 0, nullptr, &base))) dir = base;
    CoTaskMemFree(base);
    if (dir.empty()) return std::nullopt;
    return dir / L"ShellThumbs" / L"diagnostics.log";
}

} // namespace

std::optional<std::string> PlatformService::PickFolderUtf8(HWND owner, const wchar_t* title) {
    IFileOpenDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg))) || !dlg) {
        return std::nullopt;
    }

    std::optional<std::string> result;
    DWORD opts = 0;
    dlg->GetOptions(&opts);
    dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    if (title) dlg->SetTitle(title);

    if (SUCCEEDED(dlg->Show(owner))) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(dlg->GetResult(&item)) && item) {
            PWSTR path = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
                result = Utf8FromWide(path);
                CoTaskMemFree(path);
            }
            item->Release();
        }
    }
    dlg->Release();
    return result;
}

void PlatformService::OpenExternalUrl(const wchar_t* url) {
    if (!url || !*url) return;
    ShellExecuteW(nullptr, L"open", url, nullptr, nullptr, SW_SHOWNORMAL);
}

void PlatformService::OpenExternalUrlUtf8(const std::string& url_u8) {
    if (url_u8.empty()) return;
    std::wstring wurl = WideFromUtf8(url_u8);
    if (!wurl.empty()) {
        ShellExecuteW(nullptr, L"open", wurl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
}

std::wstring PlatformService::GetDefaultBackupDir() {
    PWSTR docsPath = nullptr;
    std::wstring base = L"C:\\Users\\Public\\Documents";
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &docsPath)) && docsPath) {
        base = docsPath;
        CoTaskMemFree(docsPath);
    }
    return base + L"\\ShellThumbs\\Backup";
}

BackupFileInfo PlatformService::InspectBackupFile(const std::string& backup_dir_u8) {
    std::wstring dirW = WideFromUtf8(backup_dir_u8);
    std::filesystem::path filePath = std::filesystem::path(dirW) / L"ShellThumbs-settings.json";
    SYSTEMTIME nowLocal{};
    GetLocalTime(&nowLocal);
    std::string nowStr = FormatLocalTime(nowLocal);

    BackupFileInfo info;
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (GetFileAttributesExW(filePath.c_str(), GetFileExInfoStandard, &fad) &&
        !(fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
        FILETIME localFt{};
        SYSTEMTIME fileSt{};
        FileTimeToLocalFileTime(&fad.ftLastWriteTime, &localFt);
        FileTimeToSystemTime(&localFt, &fileSt);
        info.exists = true;
        info.statusText = std::format("Backup found (checked at {})", nowStr);
        info.filenameText = "ShellThumbs-settings.json";
        info.machineText = GetComputerNameUtf8();
        info.createdText = FormatLocalTime(fileSt);
    } else {
        info.exists = false;
        info.statusText = std::format("No backup found at {}", nowStr);
        info.filenameText = "No backup found";
        info.machineText = "No backup found";
        info.createdText = "No backup found";
    }
    return info;
}

bool PlatformService::ExportBackupToDir(const std::string& backup_dir_u8) {
    std::filesystem::path dir(WideFromUtf8(backup_dir_u8));
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    std::filesystem::path file = dir / L"ShellThumbs-settings.json";
    return NativeRegistryService::ExportSettingsToFile(file.wstring());
}

bool PlatformService::ImportBackupFromDir(const std::string& backup_dir_u8) {
    std::filesystem::path file = std::filesystem::path(WideFromUtf8(backup_dir_u8)) / L"ShellThumbs-settings.json";
    return NativeRegistryService::ImportSettingsFromFile(file.wstring());
}

DiagnosticsLogReadResult PlatformService::ReadDiagnosticsLog() {
    auto logPath = GetDiagnosticsLogPath();
    if (!logPath) {
        return {false, "Unable to resolve %LOCALAPPDATA%."};
    }
    std::error_code ec;
    if (!std::filesystem::exists(*logPath, ec)) {
        return {false, ""};
    }
    std::ifstream in(*logPath, std::ios::binary | std::ios::ate);
    if (!in.is_open()) {
        return {false, "Unable to open diagnostics.log."};
    }
    const std::streamoff totalSize = in.tellg();
    if (totalSize <= 0) {
        return {false, ""};
    }
    constexpr std::streamoff kMaxTailBytes = 8192;
    const bool truncated = totalSize > kMaxTailBytes;
    const std::streamoff readSize = truncated ? kMaxTailBytes : totalSize;
    in.seekg(totalSize - readSize, std::ios::beg);
    std::string content(static_cast<size_t>(readSize), '\0');
    in.read(content.data(), readSize);
    content.resize(static_cast<size_t>(in.gcount()));
    if (content.empty()) {
        return {false, ""};
    }
    if (truncated) {
        content = "... (truncated)\n" + content;
    }
    // Enrich legacy raw HRESULT tags for readability
    auto replaceAll = [](std::string& s, const std::string& from, const std::string& to) {
        size_t pos = 0;
        while ((pos = s.find(from, pos)) != std::string::npos) {
            s.replace(pos, from.size(), to);
            pos += to.size();
        }
    };
    replaceAll(content, "error:0x80004005", "Failed to parse or render file (0x80004005)");
    replaceAll(content, "error:0x80070057", "Invalid file data or unsupported variant (0x80070057)");
    replaceAll(content, "error:0x8007000E", "Out of memory (0x8007000E)");
    replaceAll(content, "error:0x80070005", "Access denied (0x80070005)");
    replaceAll(content, "error:0x80004001", "Handler not implemented (0x80004001)");
    return {true, std::move(content)};
}

void PlatformService::ClearDiagnosticsLog() {
    if (auto logPath = GetDiagnosticsLogPath()) {
        std::error_code ec;
        std::filesystem::remove(*logPath, ec);
    }
}

bool PlatformService::CopyTextToClipboard(HWND owner, const std::string& text_u8) {
    if (text_u8.empty()) return false;
    std::wstring wide = WideFromUtf8(text_u8);
    if (wide.empty()) return false;
    if (!OpenClipboard(owner)) return false;
    EmptyClipboard();
    const size_t bytes = (wide.size() + 1) * sizeof(wchar_t);
    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!hMem) {
        CloseClipboard();
        return false;
    }
    void* pMem = GlobalLock(hMem);
    if (!pMem) {
        GlobalFree(hMem);
        CloseClipboard();
        return false;
    }
    std::memcpy(pMem, wide.c_str(), bytes);
    GlobalUnlock(hMem);
    if (!SetClipboardData(CF_UNICODETEXT, hMem)) {
        GlobalFree(hMem);
        CloseClipboard();
        return false;
    }
    CloseClipboard();
    return true;
}

} // namespace ShellThumbs::App
