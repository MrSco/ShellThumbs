#define _CRT_SECURE_NO_WARNINGS
// SPDX-License-Identifier: MIT
// UniversalHandlers.cpp: Implements UniversalThumbnailProvider, UniversalPreviewHandler,
// SEH/C++ fault isolation, LRU thumbnail cache, and COM class factory exports.
#include "UniversalHandlers.h"
#include "../common/CodeExtensions.h"
#include <appmodel.h>
#include <shlwapi.h>
#include <shlobj.h>
#include <new>
#include <mutex>
#include <list>
#include <unordered_map>
#include <vector>
#include <cstdint>
#include <string>
#include <cstdarg>
#include <cstdio>

#pragma comment(lib, "shlwapi.lib")

static LONG g_objects = 0;
static LONG g_locks = 0;

namespace ShellThumbs {

namespace {

bool IsPackagedHandlerEnabled(const wchar_t* ext, bool isThumbnail, const wchar_t* rawFileExt = nullptr) {
    UINT32 len = 0;
    if (GetCurrentPackageFullName(&len, nullptr) != ERROR_INSUFFICIENT_BUFFER) {
        return true;
    }
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\ShellThumbs\\Settings\\PackagedHandlers", 0, KEY_READ, &hKey) !=
        ERROR_SUCCESS) {
        return true;
    }
    std::wstring valName;
    if (ext && *ext) {
        valName = std::wstring(isThumbnail ? L"Thumb_" : L"Prev_") + ext;
    } else if (rawFileExt && *rawFileExt) {
        switch (GetCodeExtensionGroup(rawFileExt)) {
        case CodeGroup::Programming:
            valName = L"CodeGroup_Programming";
            break;
        case CodeGroup::ShellScripts:
            valName = L"CodeGroup_ShellScripts";
            break;
        case CodeGroup::ConfigData:
            valName = L"CodeGroup_ConfigData";
            break;
        }
    } else {
        valName = L"CodePreview";
    }
    DWORD val = 1;
    DWORD type = 0;
    DWORD size = sizeof(val);
    LONG rc = RegQueryValueExW(hKey, valName.c_str(), nullptr, &type, reinterpret_cast<BYTE*>(&val), &size);
    RegCloseKey(hKey);
    if (rc == ERROR_SUCCESS && type == REG_DWORD) {
        return val != 0;
    }
    return true;
}

struct CacheKey {
    std::wstring path;
    uint64_t size{0};
    uint64_t mtime{0};
    UINT edge{0};
    uint32_t settingsHash{0};

    bool operator==(const CacheKey& o) const {
        return edge == o.edge && size == o.size && mtime == o.mtime && settingsHash == o.settingsHash &&
               _wcsicmp(path.c_str(), o.path.c_str()) == 0;
    }
};

struct CacheKeyHash {
    size_t operator()(const CacheKey& k) const {
        size_t h = std::hash<uint64_t>{}(k.size ^ (k.mtime << 16) ^ ((uint64_t)k.edge << 32) ^
                                         ((uint64_t)k.settingsHash << 48));
        for (wchar_t c : k.path) {
            h = h * 31 + (size_t)towlower(c);
        }
        return h;
    }
};

static uint32_t GetSvgSettingsHash() {
    uint32_t hash = 1; // default: mode 1 (adaptive)
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\ShellThumbs\\Settings", 0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        DWORD dwMode = 1;
        DWORD cb = sizeof(dwMode);
        RegQueryValueExW(hKey, L"SvgColorMode", nullptr, nullptr, (LPBYTE)&dwMode, &cb);
        DWORD dwColor = 0x00FFFFFF;
        cb = sizeof(dwColor);
        RegQueryValueExW(hKey, L"SvgColor", nullptr, nullptr, (LPBYTE)&dwColor, &cb);
        RegCloseKey(hKey);
        hash = (dwMode << 24) | (dwColor & 0x00FFFFFF);
    }
    return hash;
}

static DWORD ReadSettingsDword(const wchar_t* valueName, DWORD defaultVal) {
    HKEY hKey = nullptr;
    DWORD val = defaultVal;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\ShellThumbs\\Settings", 0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        DWORD cb = sizeof(val);
        RegQueryValueExW(hKey, valueName, nullptr, nullptr, reinterpret_cast<LPBYTE>(&val), &cb);
        RegCloseKey(hKey);
    }
    return val;
}

static uint64_t GetMaxFileSizeBytesForExt(const wchar_t* ext) {
    if (!ext || !*ext) return 0;

    auto toBytes = [](uint64_t mb) -> uint64_t { return mb * 1024ull * 1024ull; };
    auto lookupLimit = [&](const wchar_t* regKey, const uint64_t* table, size_t count, DWORD defIdx) -> uint64_t {
        DWORD idx = ReadSettingsDword(regKey, defIdx);
        if (idx >= count) idx = defIdx;
        return toBytes(table[idx]);
    };

    const FormatDescriptor* desc = FormatRegistry::FindByExtension(ext);
    if (desc && desc->extension && *desc->extension) {
        switch (desc->category) {
        case FormatCategory::Svg: {
            static constexpr uint64_t kSizes[] = {0, 10, 25, 50, 100};
            return lookupLimit(L"SvgMaxFileSizeMB", kSizes, ARRAYSIZE(kSizes), 3);
        }
        case FormatCategory::Vector: {
            static constexpr uint64_t kSizes[] = {0, 50, 100, 250, 500, 1024};
            return lookupLimit(L"DesignMaxFileSizeMB", kSizes, ARRAYSIZE(kSizes), 3);
        }
        case FormatCategory::Mesh3D: {
            static constexpr uint64_t kSizes[] = {0, 50, 100, 250, 500, 1024};
            return lookupLimit(L"Model3dMaxFileSizeMB", kSizes, ARRAYSIZE(kSizes), 3);
        }
        case FormatCategory::Cad: {
            static constexpr uint64_t kSizes[] = {0, 50, 100, 250, 500};
            return lookupLimit(L"CadMaxFileSizeMB", kSizes, ARRAYSIZE(kSizes), 3);
        }
        case FormatCategory::Cnc: {
            static constexpr uint64_t kSizes[] = {0, 25, 50, 100, 250};
            return lookupLimit(L"CncMaxFileSizeMB", kSizes, ARRAYSIZE(kSizes), 3);
        }
        case FormatCategory::Media: {
            static constexpr uint64_t kSizes[] = {0, 50, 100, 250, 500, 1024};
            return lookupLimit(L"MediaMaxFileSizeMB", kSizes, ARRAYSIZE(kSizes), 3);
        }
        case FormatCategory::Raw: {
            static constexpr uint64_t kSizes[] = {0, 50, 100, 200, 500};
            return lookupLimit(L"RawMaxFileSizeMB", kSizes, ARRAYSIZE(kSizes), 3);
        }
        case FormatCategory::Document: {
            static constexpr uint64_t kSizes[] = {0, 25, 50, 100, 250};
            return lookupLimit(L"DocMaxFileSizeMB", kSizes, ARRAYSIZE(kSizes), 3);
        }
        case FormatCategory::Table: {
            static constexpr uint64_t kSizes[] = {0, 10, 25, 50, 100, 250};
            return lookupLimit(L"TableMaxFileSizeMB", kSizes, ARRAYSIZE(kSizes), 3);
        }
        case FormatCategory::Font: {
            static constexpr uint64_t kSizes[] = {0, 10, 25, 50};
            return lookupLimit(L"FontMaxFileSizeMB", kSizes, ARRAYSIZE(kSizes), 2);
        }
        }
    }

    static constexpr uint64_t kCodeSizes[] = {0, 5, 10, 25, 50};
    return lookupLimit(L"CodeMaxFileSizeMB", kCodeSizes, ARRAYSIZE(kCodeSizes), 2);
}

static std::wstring ReadRegSettingString(const wchar_t* name) {
    std::wstring out;
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\ShellThumbs\\Settings", 0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        DWORD type = 0;
        DWORD size = 0;
        if (RegQueryValueExW(hKey, name, nullptr, &type, nullptr, &size) == ERROR_SUCCESS &&
            (type == REG_SZ || type == REG_EXPAND_SZ) && size >= sizeof(wchar_t)) {
            out.resize(size / sizeof(wchar_t), L'\0');
            if (RegQueryValueExW(hKey, name, nullptr, &type, reinterpret_cast<LPBYTE>(out.data()), &size) ==
                ERROR_SUCCESS) {
                while (!out.empty() && out.back() == L'\0')
                    out.pop_back();
            } else {
                out.clear();
            }
        }
        RegCloseKey(hKey);
    }
    return out;
}

static std::wstring FormatDiagnosticHresult(HRESULT hr, const wchar_t* ext) {
    wchar_t hexBuf[16]{};
    _snwprintf_s(hexBuf, _TRUNCATE, L"0x%08X", static_cast<unsigned>(hr));

    const wchar_t* desc = nullptr;
    switch (hr) {
    case E_FAIL:
        if (ext && _wcsicmp(ext, L".obj") == 0)
            desc = L"Not a valid Wavefront 3D .obj file (e.g. COFF/binary .obj) or parse failed";
        else
            desc = L"Failed to parse or render file";
        break;
    case E_INVALIDARG:
        desc = L"Invalid file data or unsupported variant";
        break;
    case E_OUTOFMEMORY:
        desc = L"Out of memory";
        break;
    case E_ACCESSDENIED:
        desc = L"Access denied";
        break;
    case E_NOTIMPL:
        desc = L"Handler not implemented";
        break;
    case HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE):
        desc = L"File exceeds maximum size limit";
        break;
    default: {
        wchar_t* sysMsg = nullptr;
        DWORD n =
            FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                           nullptr, static_cast<DWORD>(hr), 0, reinterpret_cast<LPWSTR>(&sysMsg), 0, nullptr);
        if (n > 0 && sysMsg) {
            std::wstring s(sysMsg, n);
            LocalFree(sysMsg);
            while (!s.empty() && (s.back() == L'\r' || s.back() == L'\n' || s.back() == L' '))
                s.pop_back();
            if (!s.empty()) return s + L" (" + hexBuf + L")";
        }
        return std::wstring(L"Error ") + hexBuf;
    }
    }
    return std::wstring(desc) + L" (" + hexBuf + L")";
}

static void LogDiagnosticEvent(const wchar_t* kind, const wchar_t* ext, const wchar_t* path, const wchar_t* detail) {
    if (ReadSettingsDword(L"DiagnosticsLogging", 1) == 0) return;

    static std::mutex s_logMtx;
    std::lock_guard<std::mutex> lock(s_logMtx);

    // LocalLow, because the preview host can't write anywhere else.
    PWSTR base = nullptr;
    std::wstring dir;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppDataLow, 0, nullptr, &base))) dir = base;
    CoTaskMemFree(base);
    if (dir.empty()) return;
    dir += L"\\ShellThumbs";
    CreateDirectoryW(dir.c_str(), nullptr);
    std::wstring logPath = dir + L"\\diagnostics.log";

    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (GetFileAttributesExW(logPath.c_str(), GetFileExInfoStandard, &fad)) {
        const uint64_t logSize = (static_cast<uint64_t>(fad.nFileSizeHigh) << 32) | fad.nFileSizeLow;
        if (logSize > 512ULL * 1024ULL) {
            std::wstring oldPath = dir + L"\\diagnostics.log.old";
            MoveFileExW(logPath.c_str(), oldPath.c_str(), MOVEFILE_REPLACE_EXISTING);
        }
    }

    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t lineBuf[1024]{};
    _snwprintf_s(lineBuf, _TRUNCATE, L"%04u-%02u-%02u %02u:%02u:%02u | %s | %s | %s | %s\r\n", st.wYear, st.wMonth,
                 st.wDay, st.wHour, st.wMinute, st.wSecond, kind ? kind : L"", ext ? ext : L"", detail ? detail : L"",
                 path ? path : L"");

    int u8len = WideCharToMultiByte(CP_UTF8, 0, lineBuf, -1, nullptr, 0, nullptr, nullptr);
    if (u8len <= 1) return;
    std::string utf8(static_cast<size_t>(u8len - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, lineBuf, -1, utf8.data(), u8len, nullptr, nullptr);

    HANDLE hFile = CreateFileW(logPath.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                               OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(hFile, utf8.data(), static_cast<DWORD>(utf8.size()), &written, nullptr);
        CloseHandle(hFile);
    }
}

static bool IsBinaryCoffObjFile(const wchar_t* path, IStream* stream) {
    uint8_t buf[64]{};
    DWORD n = 0;
    if (stream) {
        LARGE_INTEGER zero{};
        stream->Seek(zero, STREAM_SEEK_SET, nullptr);
        ULONG read = 0;
        if (SUCCEEDED(stream->Read(buf, sizeof(buf), &read))) n = read;
        stream->Seek(zero, STREAM_SEEK_SET, nullptr);
    } else if (path && path[0]) {
        HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                               OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            ReadFile(h, buf, sizeof(buf), &n, nullptr);
            CloseHandle(h);
        }
    }
    if (n < 4) return false;
    // COFF machine headers (x86 0x014C, x64 0x8664, ARM64 0xAA64, anon/import 0x0000FFFF)
    if ((buf[0] == 0x4C && buf[1] == 0x01) || (buf[0] == 0x64 && buf[1] == 0x86) ||
        (buf[0] == 0x64 && buf[1] == 0xAA) || (buf[0] == 0x00 && buf[1] == 0x00 && buf[2] == 0xFF && buf[3] == 0xFF)) {
        return true;
    }
    for (DWORD i = 0; i < n; ++i) {
        if (buf[i] == 0) return true;
    }
    return false;
}

static bool ShouldSkipFilePath(const wchar_t* path, const wchar_t*& outReason) {
    outReason = nullptr;
    if (!path || !path[0]) return false;

    auto readFlag = [](const wchar_t* name, DWORD defVal) -> bool {
        HKEY hKey = nullptr;
        DWORD val = defVal;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\ShellThumbs\\Settings", 0, KEY_READ, &hKey) == ERROR_SUCCESS) {
            DWORD cb = sizeof(val);
            RegQueryValueExW(hKey, name, nullptr, nullptr, reinterpret_cast<LPBYTE>(&val), &cb);
            RegCloseKey(hKey);
        }
        return val != 0;
    };

    if (readFlag(L"SkipNetworkPaths", 0)) {
        if (PathIsUNCW(path)) {
            outReason = L"skipped:network-path";
            return true;
        }
        if (wcslen(path) >= 3 && path[1] == L':' && (path[2] == L'\\' || path[2] == L'/')) {
            wchar_t root[4] = {path[0], L':', L'\\', L'\0'};
            if (GetDriveTypeW(root) == DRIVE_REMOTE) {
                outReason = L"skipped:network-drive";
                return true;
            }
        }
    }

    if (readFlag(L"SkipCloudPlaceholders", 1)) {
        DWORD attrs = GetFileAttributesW(path);
        if (attrs != INVALID_FILE_ATTRIBUTES) {
            constexpr DWORD kRecallOnOpen = 0x00040000;
            constexpr DWORD kRecallOnDataAccess = 0x00400000;
            if ((attrs & (FILE_ATTRIBUTE_OFFLINE | kRecallOnOpen | kRecallOnDataAccess)) != 0) {
                outReason = L"skipped:cloud-placeholder";
                return true;
            }
        }
    }

    std::wstring excluded = ReadRegSettingString(L"ExcludedFolders");
    if (!excluded.empty()) {
        std::wstring normPath = path;
        for (wchar_t& c : normPath) {
            if (c == L'/')
                c = L'\\';
            else
                c = static_cast<wchar_t>(towlower(c));
        }
        size_t pos = 0;
        while (pos < excluded.size()) {
            size_t sep = excluded.find_first_of(L";\r\n", pos);
            std::wstring entry = (sep == std::wstring::npos) ? excluded.substr(pos) : excluded.substr(pos, sep - pos);
            pos = (sep == std::wstring::npos) ? excluded.size() : sep + 1;
            while (!entry.empty() &&
                   (entry.back() == L' ' || entry.back() == L'\t' || entry.back() == L'\\' || entry.back() == L'/')) {
                entry.pop_back();
            }
            size_t lead = 0;
            while (lead < entry.size() && (entry[lead] == L' ' || entry[lead] == L'\t'))
                ++lead;
            if (lead > 0) entry.erase(0, lead);
            if (entry.empty()) continue;

            for (wchar_t& c : entry) {
                if (c == L'/')
                    c = L'\\';
                else
                    c = static_cast<wchar_t>(towlower(c));
            }
            if (normPath.size() >= entry.size() && normPath.compare(0, entry.size(), entry) == 0 &&
                (normPath.size() == entry.size() || normPath[entry.size()] == L'\\')) {
                outReason = L"skipped:excluded-folder";
                return true;
            }
            std::wstring seg = L"\\" + entry + L"\\";
            if (normPath.find(seg) != std::wstring::npos) {
                outReason = L"skipped:excluded-folder";
                return true;
            }
        }
    }
    return false;
}

struct CacheEntry {
    CacheKey key;
    HBITMAP hBitmap{nullptr};
    size_t bytes{0};
};

static size_t GetBitmapBytes(HBITMAP bmp) {
    BITMAP bm{};
    if (!bmp || GetObjectW(bmp, sizeof(bm), &bm) == 0) return 0;
    return static_cast<size_t>(bm.bmWidthBytes) * static_cast<size_t>(bm.bmHeight > 0 ? bm.bmHeight : -bm.bmHeight);
}

class ThumbnailCache {
    std::mutex mtx_;
    std::list<CacheEntry> entries_;
    std::unordered_map<CacheKey, std::list<CacheEntry>::iterator, CacheKeyHash> map_;
    const size_t maxCapacity_{64};
    const size_t maxBytes_{64ULL * 1024ULL * 1024ULL};
    size_t totalBytes_{0};

  public:
    ~ThumbnailCache() { Clear(); }
    void Clear() {
        std::lock_guard<std::mutex> lock(mtx_);
        for (auto& e : entries_) {
            if (e.hBitmap) DeleteObject(e.hBitmap);
        }
        entries_.clear();
        map_.clear();
        totalBytes_ = 0;
    }

    bool TryGet(const CacheKey& key, HBITMAP* outBmp) {
        if (!outBmp) return false;
        *outBmp = nullptr;
        std::lock_guard<std::mutex> lock(mtx_);
        auto it = map_.find(key);
        if (it != map_.end()) {
            entries_.splice(entries_.begin(), entries_, it->second);
            HBITMAP copy = (HBITMAP)CopyImage(it->second->hBitmap, IMAGE_BITMAP, 0, 0, LR_CREATEDIBSECTION);
            if (copy) {
                *outBmp = copy;
                return true;
            }
        }
        return false;
    }

    void Put(const CacheKey& key, HBITMAP bmp) {
        if (!bmp) return;
        HBITMAP copy = (HBITMAP)CopyImage(bmp, IMAGE_BITMAP, 0, 0, LR_CREATEDIBSECTION);
        if (!copy) return;

        size_t entryBytes = GetBitmapBytes(copy);
        std::lock_guard<std::mutex> lock(mtx_);
        auto it = map_.find(key);
        if (it != map_.end()) {
            if (it->second->hBitmap) DeleteObject(it->second->hBitmap);
            totalBytes_ -= it->second->bytes;
            it->second->hBitmap = copy;
            it->second->bytes = entryBytes;
            totalBytes_ += entryBytes;
            entries_.splice(entries_.begin(), entries_, it->second);
            return;
        }

        while (!entries_.empty() && (entries_.size() >= maxCapacity_ || (totalBytes_ + entryBytes > maxBytes_))) {
            auto& last = entries_.back();
            if (last.hBitmap) DeleteObject(last.hBitmap);
            totalBytes_ -= last.bytes;
            map_.erase(last.key);
            entries_.pop_back();
        }

        entries_.push_front({key, copy, entryBytes});
        totalBytes_ += entryBytes;
        map_[key] = entries_.begin();
    }
};

static ThumbnailCache g_thumbCache;

static HRESULT InvokeThumbnailWithSeh(HRESULT (*pfn)(LPCWSTR, IStream*, UINT, UINT, HBITMAP*), LPCWSTR path,
                                      IStream* stream, UINT edge, HBITMAP* bitmap) {
    __try {
        return pfn(path, stream, edge, edge, bitmap);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
#ifdef _DEBUG
        wchar_t msg[128];
        swprintf_s(msg, L"[ShellThumbs] SEH exception 0x%08X in thumbnail renderer\n", GetExceptionCode());
        OutputDebugStringW(msg);
#endif
        return E_FAIL;
    }
}

static HRESULT SafeInvokeThumbnailRenderer(HRESULT (*pfn)(LPCWSTR, IStream*, UINT, UINT, HBITMAP*), LPCWSTR path,
                                           IStream* stream, UINT edge, HBITMAP* bitmap) {
    if (!pfn) return E_POINTER;
    try {
        return InvokeThumbnailWithSeh(pfn, path, stream, edge, bitmap);
    } catch (...) {
        return E_FAIL;
    }
}

static HRESULT InvokePreviewWithSeh(HRESULT (*pfn)(LPCWSTR, IStream*, HWND), LPCWSTR path, IStream* stream, HWND hwnd) {
    __try {
        return pfn(path, stream, hwnd);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
#ifdef _DEBUG
        wchar_t msg[128];
        swprintf_s(msg, L"[ShellThumbs] SEH exception 0x%08X in preview renderer\n", GetExceptionCode());
        OutputDebugStringW(msg);
#endif
        return E_FAIL;
    }
}

static HRESULT SafeInvokePreviewRenderer(HRESULT (*pfn)(LPCWSTR, IStream*, HWND), LPCWSTR path, IStream* stream,
                                         HWND hwnd) {
    if (!pfn) return E_POINTER;
    try {
        return InvokePreviewWithSeh(pfn, path, stream, hwnd);
    } catch (...) {
        return E_FAIL;
    }
}

// Explorer starts prevhost.exe with low integrity, but other file managers (RustyFiles, for one) start it with a plain
// CoCreateInstance, which gives it all of the user's rights. So take those away ourselves before looking at a file: a
// low-integrity process can't write to the user's files or settings. It can't be undone, and only applies to the preview
// host, never to a program that loaded us into itself. False = we are in the host and couldn't.
static bool EnterSandbox() {
    wchar_t exe[MAX_PATH];
    const DWORD len = GetModuleFileNameW(nullptr, exe, ARRAYSIZE(exe));
    const wchar_t* name = wcsrchr(exe, L'\\');
    if (!len || len >= ARRAYSIZE(exe) || !name || _wcsicmp(name + 1, L"prevhost.exe") != 0) return true;

    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
    alignas(TOKEN_MANDATORY_LABEL) BYTE buf[sizeof(TOKEN_MANDATORY_LABEL) + SECURITY_MAX_SID_SIZE];
    DWORD n = 0;
    bool ok = false;
    if (GetTokenInformation(token, TokenIntegrityLevel, buf, sizeof(buf), &n)) {
        PSID have = reinterpret_cast<TOKEN_MANDATORY_LABEL*>(buf)->Label.Sid;
        ok = *GetSidSubAuthority(have, *GetSidSubAuthorityCount(have) - 1u) <= SECURITY_MANDATORY_LOW_RID;
    }
    CloseHandle(token);
    // Only ask to change it when it needs changing: once it is low, Windows refuses even the asking
    if (!ok && OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY | TOKEN_ADJUST_DEFAULT, &token)) {
        BYTE sid[SECURITY_MAX_SID_SIZE];
        DWORD size = sizeof(sid);
        TOKEN_MANDATORY_LABEL low{};
        low.Label.Attributes = SE_GROUP_INTEGRITY;
        low.Label.Sid = sid;
        ok = CreateWellKnownSid(WinLowLabelSid, nullptr, sid, &size) &&
             SetTokenInformation(token, TokenIntegrityLevel, &low, sizeof(low) + size);
        CloseHandle(token);
    }
    return ok;
}

static HRESULT InitializeFromStream(IStream* stream, Microsoft::WRL::ComPtr<IStream>& outStream,
                                    std::wstring& outPath) {
    if (!stream) return E_INVALIDARG;
    outStream = stream;
    outPath.clear();

    STATSTG stat{};
    if (SUCCEEDED(stream->Stat(&stat, STATFLAG_DEFAULT)) && stat.pwcsName) {
        // Usually only a file name. Never look for that in whatever folder this process happens to be in.
        if (!PathIsRelativeW(stat.pwcsName) && PathFileExistsW(stat.pwcsName)) {
            outPath = stat.pwcsName;
        }
        CoTaskMemFree(stat.pwcsName);
    }

    if (outPath.empty()) {
        static const GUID IID_IFileHandleProvider_Local = {
            0xe442f963, 0xf611, 0x4778, {0xbc, 0x11, 0x0c, 0xe9, 0x0e, 0x31, 0x96, 0x93}};
        struct IFileHandleProviderLocal : public IUnknown {
            virtual HRESULT STDMETHODCALLTYPE GetHandle(HANDLE* phFile) = 0;
        };
        Microsoft::WRL::ComPtr<IFileHandleProviderLocal> fhp;
        if (SUCCEEDED(stream->QueryInterface(IID_IFileHandleProvider_Local, (void**)&fhp)) && fhp) {
            HANDLE hFile = INVALID_HANDLE_VALUE;
            if (SUCCEEDED(fhp->GetHandle(&hFile)) && hFile != INVALID_HANDLE_VALUE) {
                wchar_t finalPath[MAX_PATH];
                DWORD len = GetFinalPathNameByHandleW(hFile, finalPath, MAX_PATH, FILE_NAME_NORMALIZED);
                if (len > 0 && len < MAX_PATH) {
                    outPath = (wcsncmp(finalPath, L"\\\\?\\", 4) == 0) ? (finalPath + 4) : finalPath;
                }
            }
        }
    }
    return S_OK;
}

static HRESULT InitializeFromShellItem(IShellItem* psi, Microsoft::WRL::ComPtr<IStream>& outStream,
                                       std::wstring& outPath) {
    if (!psi) return E_INVALIDARG;
    outStream.Reset();
    outPath.clear();
    LPWSTR path = nullptr;
    if (SUCCEEDED(psi->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
        outPath = path;
        CoTaskMemFree(path);
    }
    return S_OK;
}

} // namespace

// â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€
// Universal Thumbnail Provider
// â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€
UniversalThumbnailProvider::UniversalThumbnailProvider(const FormatDescriptor* desc) : refs_(1), desc_(desc) {
    InterlockedIncrement(&g_objects);
}

UniversalThumbnailProvider::~UniversalThumbnailProvider() {
    InterlockedDecrement(&g_objects);
}

HRESULT UniversalThumbnailProvider::QueryInterface(REFIID riid, void** ppv) {
    if (!ppv) return E_POINTER;
    *ppv = nullptr;

    if (riid == IID_IUnknown || riid == IID_IThumbnailProvider) {
        *ppv = static_cast<IThumbnailProvider*>(this);
    } else if (riid == IID_IExtractImage) {
        *ppv = static_cast<IExtractImage*>(this);
    } else if (riid == IID_IPersistFile || riid == IID_IPersist) {
        *ppv = static_cast<IPersistFile*>(this);
    } else if (riid == IID_IInitializeWithStream) {
        // Always offered: Windows gives thumbnail code in its isolated host a stream and never a path.
        *ppv = static_cast<IInitializeWithStream*>(this);
    } else if (riid == IID_IInitializeWithFile) {
        *ppv = static_cast<IInitializeWithFile*>(this);
    } else if (riid == IID_IInitializeWithItem) {
        *ppv = static_cast<IInitializeWithItem*>(this);
    } else {
        return E_NOINTERFACE;
    }

    AddRef();
    return S_OK;
}

ULONG UniversalThumbnailProvider::AddRef() {
    return InterlockedIncrement(&refs_);
}

ULONG UniversalThumbnailProvider::Release() {
    ULONG n = InterlockedDecrement(&refs_);
    if (!n) delete this;
    return n;
}

HRESULT UniversalThumbnailProvider::Initialize(IStream* stream, DWORD) {
    return InitializeFromStream(stream, stream_, filePath_);
}

HRESULT UniversalThumbnailProvider::Initialize(LPCWSTR pszFilePath, DWORD) {
    if (!pszFilePath) return E_INVALIDARG;
    filePath_ = pszFilePath;
    stream_.Reset();
    return S_OK;
}

HRESULT UniversalThumbnailProvider::Initialize(IShellItem* psi, DWORD) {
    return InitializeFromShellItem(psi, stream_, filePath_);
}

HRESULT UniversalThumbnailProvider::GetThumbnail(UINT edge, HBITMAP* bitmap, WTS_ALPHATYPE* alpha) {
    if (!bitmap || !alpha || !desc_) return E_INVALIDARG;
    *bitmap = nullptr;
    *alpha = WTSAT_ARGB;

    const FormatDescriptor* activeDesc = desc_;
    CacheKey key;
    key.edge = edge;

    if (!filePath_.empty()) {
        key.path = filePath_;
        WIN32_FILE_ATTRIBUTE_DATA fad{};
        if (GetFileAttributesExW(filePath_.c_str(), GetFileExInfoStandard, &fad)) {
            key.size = ((uint64_t)fad.nFileSizeHigh << 32) | fad.nFileSizeLow;
            key.mtime = ((uint64_t)fad.ftLastWriteTime.dwHighDateTime << 32) | fad.ftLastWriteTime.dwLowDateTime;
        }

        const wchar_t* dot = wcsrchr(filePath_.c_str(), L'.');
        if (dot) {
            const FormatDescriptor* extDesc = FormatRegistry::FindByExtension(dot);
            if (extDesc) activeDesc = extDesc;
            if (_wcsicmp(dot, L".svg") == 0) {
                key.settingsHash = GetSvgSettingsHash();
            }
        }
    } else if (stream_) {
        STATSTG stat{};
        if (SUCCEEDED(stream_->Stat(&stat, STATFLAG_DEFAULT))) {
            key.size = stat.cbSize.QuadPart;
            key.mtime = ((uint64_t)stat.mtime.dwHighDateTime << 32) | stat.mtime.dwLowDateTime;
            if (stat.pwcsName) {
                key.path = stat.pwcsName;
                const wchar_t* dot = wcsrchr(stat.pwcsName, L'.');
                if (dot) {
                    const FormatDescriptor* extDesc = FormatRegistry::FindByExtension(dot);
                    if (extDesc) activeDesc = extDesc;
                    if (_wcsicmp(dot, L".svg") == 0) {
                        key.settingsHash = GetSvgSettingsHash();
                    }
                }
                CoTaskMemFree(stat.pwcsName);
            }
        }
    }

    const wchar_t* queryExt = activeDesc ? activeDesc->extension : (desc_ ? desc_->extension : L"");
    if (!IsPackagedHandlerEnabled(queryExt, true)) {
        return WTS_E_FAILEDEXTRACTION;
    }

    // Check in-memory thumbnail cache
    if (!key.path.empty() && g_thumbCache.TryGet(key, bitmap)) {
        return S_OK;
    }

    // Check exclusion rules (network paths, cloud placeholders, excluded folders)
    const wchar_t* skipReason = nullptr;
    if (ShouldSkipFilePath(key.path.c_str(), skipReason)) {
        LogDiagnosticEvent(L"Thumb", queryExt, key.path.c_str(), skipReason);
        return E_FAIL;
    }

    // Check maximum file size threshold
    if (key.size > 0) {
        uint64_t maxLimit = GetMaxFileSizeBytesForExt(queryExt);
        if (maxLimit > 0 && key.size > maxLimit) {
            LogDiagnosticEvent(L"Thumb", queryExt, key.path.c_str(), L"skipped:max-file-size");
            return HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE);
        }
    }

    if (!activeDesc || !activeDesc->renderThumbnail) return E_NOTIMPL;
    if (queryExt && _wcsicmp(queryExt, L".obj") == 0 && IsBinaryCoffObjFile(filePath_.c_str(), stream_.Get())) {
        LogDiagnosticEvent(L"Thumb", queryExt, key.path.c_str(), L"Skipped binary COFF .obj object file");
        return E_FAIL;
    }
    if (stream_) {
        LARGE_INTEGER zero{};
        HRESULT hrSeek = stream_->Seek(zero, STREAM_SEEK_SET, nullptr);
        if (FAILED(hrSeek) && filePath_.empty()) return hrSeek;
    }

    HRESULT hr =
        SafeInvokeThumbnailRenderer(activeDesc->renderThumbnail, filePath_.c_str(), stream_.Get(), edge, bitmap);
    if (FAILED(hr)) {
        LogDiagnosticEvent(L"Thumb", queryExt, key.path.c_str(), FormatDiagnosticHresult(hr, queryExt).c_str());
    }

    if (SUCCEEDED(hr) && *bitmap) {
        // Inspect bitmap alpha channel
        DIBSECTION ds{};
        if (GetObject(*bitmap, sizeof(ds), &ds) == sizeof(ds) && ds.dsBm.bmBits) {
            if (ds.dsBm.bmBitsPixel == 32) {
                uint8_t* p = (uint8_t*)ds.dsBm.bmBits;
                size_t totalPixels = (size_t)ds.dsBm.bmWidth * (size_t)(std::abs(ds.dsBm.bmHeight));
                bool hasZeroAlpha = false;
                bool hasNonZeroAlpha = false;
                for (size_t i = 0; i < totalPixels; ++i) {
                    if (p[i * 4 + 3] == 0)
                        hasZeroAlpha = true;
                    else
                        hasNonZeroAlpha = true;
                    if (hasZeroAlpha && hasNonZeroAlpha) break;
                }
                if (!hasNonZeroAlpha) {
                    // All alpha bytes are 0 (standard GDI rendering).
                    // Fill alpha channel with 0xFF so it's fully opaque, and report WTSAT_RGB.
                    for (size_t i = 0; i < totalPixels; ++i) {
                        p[i * 4 + 3] = 0xFF;
                    }
                    *alpha = WTSAT_RGB;
                } else if (!hasZeroAlpha) {
                    // All pixels have alpha 255: fully opaque bitmap, report WTSAT_RGB so Windows Explorer preserves
                    // the background fill color!
                    *alpha = WTSAT_RGB;
                } else {
                    // Mixed alpha: genuinely transparent sprite
                    *alpha = WTSAT_ARGB;
                }
            } else {
                *alpha = WTSAT_RGB;
            }
        } else {
            *alpha = WTSAT_RGB;
        }

        if (!key.path.empty()) {
            g_thumbCache.Put(key, *bitmap);
        }
    }

    return hr;
}

HRESULT UniversalThumbnailProvider::GetLocation(LPWSTR pszPathBuffer, DWORD cch, DWORD* pdwPriority,
                                                const SIZE* prgSize, DWORD, DWORD* pdwFlags) {
    if (pszPathBuffer && cch > 0 && !filePath_.empty()) {
        wcsncpy_s(pszPathBuffer, cch, filePath_.c_str(), _TRUNCATE);
    }
    if (prgSize) {
        reqEdge_ = (std::max)(prgSize->cx, prgSize->cy);
    }
    if (pdwPriority) {
        *pdwPriority = 0;
    }
    if (pdwFlags) {
        *pdwFlags |= IEIFLAG_CACHE;
    }
    return S_OK;
}

HRESULT UniversalThumbnailProvider::Extract(HBITMAP* phBmpThumbnail) {
    if (!phBmpThumbnail) return E_POINTER;
    *phBmpThumbnail = nullptr;
    WTS_ALPHATYPE alpha = WTSAT_ARGB;
    UINT edge = reqEdge_ ? reqEdge_ : 256;
    return GetThumbnail(edge, phBmpThumbnail, &alpha);
}

HRESULT UniversalThumbnailProvider::GetClassID(CLSID* pClassID) {
    if (!pClassID) return E_POINTER;
    *pClassID = desc_ ? desc_->clsidThumbnail : CLSID_NULL;
    return S_OK;
}

HRESULT UniversalThumbnailProvider::IsDirty() {
    return S_FALSE;
}

HRESULT UniversalThumbnailProvider::Load(LPCOLESTR pszFileName, DWORD dwMode) {
    return Initialize(pszFileName, dwMode);
}

HRESULT UniversalThumbnailProvider::Save(LPCOLESTR, BOOL) {
    return E_NOTIMPL;
}

HRESULT UniversalThumbnailProvider::SaveCompleted(LPCOLESTR) {
    return S_OK;
}

HRESULT UniversalThumbnailProvider::GetCurFile(LPOLESTR* ppszFileName) {
    if (!ppszFileName) return E_POINTER;
    *ppszFileName = nullptr;
    if (filePath_.empty()) return S_FALSE;
    size_t len = filePath_.length() + 1;
    *ppszFileName = (LPOLESTR)CoTaskMemAlloc(len * sizeof(wchar_t));
    if (!*ppszFileName) return E_OUTOFMEMORY;
    wcscpy_s(*ppszFileName, len, filePath_.c_str());
    return S_OK;
}

// â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€
// Universal Preview Handler
// â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€
UniversalPreviewHandler::UniversalPreviewHandler(const FormatDescriptor* desc)
    : refs_(1), desc_(desc), parent_(nullptr), rect_{0, 0, 0, 0} {
    InterlockedIncrement(&g_objects);
}

UniversalPreviewHandler::~UniversalPreviewHandler() {
    Unload();
    InterlockedDecrement(&g_objects);
}

HRESULT UniversalPreviewHandler::QueryInterface(REFIID riid, void** ppv) {
    if (!ppv) return E_POINTER;
    *ppv = nullptr;

    if (riid == IID_IUnknown || riid == IID_IPreviewHandler) {
        *ppv = static_cast<IPreviewHandler*>(this);
    } else if (riid == IID_IInitializeWithStream) {
        if (desc_ && desc_->preferFilePath) return E_NOINTERFACE;
        *ppv = static_cast<IInitializeWithStream*>(this);
    } else if (riid == IID_IInitializeWithFile) {
        *ppv = static_cast<IInitializeWithFile*>(this);
    } else if (riid == IID_IInitializeWithItem) {
        *ppv = static_cast<IInitializeWithItem*>(this);
    } else if (riid == IID_IOleWindow) {
        *ppv = static_cast<IOleWindow*>(this);
    } else if (riid == IID_IObjectWithSite) {
        *ppv = static_cast<IObjectWithSite*>(this);
    } else {
        return E_NOINTERFACE;
    }

    AddRef();
    return S_OK;
}

ULONG UniversalPreviewHandler::AddRef() {
    return InterlockedIncrement(&refs_);
}

ULONG UniversalPreviewHandler::Release() {
    ULONG n = InterlockedDecrement(&refs_);
    if (!n) delete this;
    return n;
}

HRESULT UniversalPreviewHandler::Initialize(IStream* stream, DWORD) {
    return InitializeFromStream(stream, stream_, filePath_);
}

HRESULT UniversalPreviewHandler::Initialize(LPCWSTR pszFilePath, DWORD) {
    if (!pszFilePath) return E_INVALIDARG;
    filePath_ = pszFilePath;
    stream_.Reset();
    return S_OK;
}

HRESULT UniversalPreviewHandler::Initialize(IShellItem* psi, DWORD) {
    return InitializeFromShellItem(psi, stream_, filePath_);
}

HRESULT UniversalPreviewHandler::SetWindow(HWND hwnd, const RECT* rect) {
    if (!hwnd || !rect) return E_INVALIDARG;
    parent_ = hwnd;
    rect_ = *rect;

    if (!host_.GetHwnd()) {
        HRESULT hr = host_.Create(parent_, rect_);
        if (FAILED(hr)) return hr;
    } else {
        host_.SetRect(rect_);
    }
    return S_OK;
}

HRESULT UniversalPreviewHandler::SetRect(const RECT* rect) {
    if (!rect) return E_INVALIDARG;
    rect_ = *rect;
    host_.SetRect(rect_);
    if (HWND hHost = host_.GetHwnd()) {
        RECT cr{0, 0, rect_.right - rect_.left, rect_.bottom - rect_.top};
        EnumChildWindows(
            hHost,
            [](HWND child, LPARAM lp) -> BOOL {
                const RECT* r = reinterpret_cast<const RECT*>(lp);
                SetWindowPos(child, nullptr, 0, 0, r->right, r->bottom, SWP_NOZORDER | SWP_NOACTIVATE);
                return TRUE;
            },
            reinterpret_cast<LPARAM>(&cr));
    }
    return S_OK;
}

HRESULT UniversalPreviewHandler::DoPreview() {
    if (!parent_ || (filePath_.empty() && !stream_) || !desc_) return E_UNEXPECTED;
    if (!EnterSandbox()) return E_ACCESSDENIED;

    if (!host_.GetHwnd()) {
        HRESULT hr = host_.Create(parent_, rect_);
        if (FAILED(hr)) return hr;
    }

    const FormatDescriptor* activeDesc = desc_;
    if (!filePath_.empty()) {
        const wchar_t* dot = wcsrchr(filePath_.c_str(), L'.');
        if (dot) {
            const FormatDescriptor* extDesc = FormatRegistry::FindByExtension(dot);
            if (extDesc) activeDesc = extDesc;
        }
    } else if (stream_) {
        STATSTG stat{};
        if (SUCCEEDED(stream_->Stat(&stat, STATFLAG_DEFAULT)) && stat.pwcsName) {
            const wchar_t* dot = wcsrchr(stat.pwcsName, L'.');
            if (dot) {
                const FormatDescriptor* extDesc = FormatRegistry::FindByExtension(dot);
                if (extDesc) activeDesc = extDesc;
            }
            CoTaskMemFree(stat.pwcsName);
        }
    }

    // Check maximum file size threshold
    uint64_t fileSize = 0;
    if (!filePath_.empty()) {
        WIN32_FILE_ATTRIBUTE_DATA fad{};
        if (GetFileAttributesExW(filePath_.c_str(), GetFileExInfoStandard, &fad)) {
            fileSize = ((uint64_t)fad.nFileSizeHigh << 32) | fad.nFileSizeLow;
        }
    } else if (stream_) {
        STATSTG stat{};
        if (SUCCEEDED(stream_->Stat(&stat, STATFLAG_DEFAULT))) {
            fileSize = stat.cbSize.QuadPart;
        }
    }
    const wchar_t* queryExt = activeDesc ? activeDesc->extension : (desc_ ? desc_->extension : L"");
    const wchar_t* rawExt = !filePath_.empty() ? wcsrchr(filePath_.c_str(), L'.') : nullptr;
    if (!IsPackagedHandlerEnabled(queryExt, false, rawExt)) {
        return E_FAIL;
    }
    const wchar_t* skipReason = nullptr;
    if (ShouldSkipFilePath(filePath_.c_str(), skipReason)) {
        LogDiagnosticEvent(L"Preview", queryExt, filePath_.c_str(), skipReason);
        return E_FAIL;
    }
    if (fileSize > 0) {
        uint64_t maxLimit = GetMaxFileSizeBytesForExt(queryExt);
        if (maxLimit > 0 && fileSize > maxLimit) {
            LogDiagnosticEvent(L"Preview", queryExt, filePath_.c_str(), L"skipped:max-file-size");
            return HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE);
        }
    }

    if (queryExt && _wcsicmp(queryExt, L".obj") == 0 && IsBinaryCoffObjFile(filePath_.c_str(), stream_.Get())) {
        LogDiagnosticEvent(L"Preview", queryExt, filePath_.c_str(), L"Skipped binary COFF .obj object file");
        return E_FAIL;
    }

    if (activeDesc && activeDesc->renderPreview) {
        if (stream_) {
            LARGE_INTEGER zero{};
            HRESULT hrSeek = stream_->Seek(zero, STREAM_SEEK_SET, nullptr);
            if (FAILED(hrSeek) && filePath_.empty()) return hrSeek;
        }
        HRESULT hr =
            SafeInvokePreviewRenderer(activeDesc->renderPreview, filePath_.c_str(), stream_.Get(), host_.GetHwnd());
        if (FAILED(hr)) {
            LogDiagnosticEvent(L"Preview", queryExt, filePath_.c_str(), FormatDiagnosticHresult(hr, queryExt).c_str());
        }
        if (SUCCEEDED(hr)) {
            // Check if renderer created a dedicated child window (e.g. Markdown, Code, PDF, GIF)
            if (::GetWindow(host_.GetHwnd(), GW_CHILD) != nullptr) {
                if (!filePath_.empty()) {
                    host_.StartWatchingFile(filePath_, [this]() {
                        // File modified on disk: notify active child window or re-invoke preview
                        HWND child = ::GetWindow(host_.GetHwnd(), GW_CHILD);
                        if (child && ::PostMessageW(child, WM_APP + 501, 0, 0)) {
                            return;
                        }
                        const FormatDescriptor* curDesc = desc_;
                        const wchar_t* curDot = wcsrchr(filePath_.c_str(), L'.');
                        if (curDot) {
                            const FormatDescriptor* extDesc = FormatRegistry::FindByExtension(curDot);
                            if (extDesc) curDesc = extDesc;
                        }
                        if (curDesc && curDesc->renderPreview) {
                            SafeInvokePreviewRenderer(curDesc->renderPreview, filePath_.c_str(), stream_.Get(),
                                                      host_.GetHwnd());
                        }
                    });
                }
                host_.Show(SW_SHOW);
                return S_OK;
            }
        }
    }

    // Set callback so host automatically repaints, aspect-fits, and re-renders on resize
    host_.SetBitmapRenderCallback([this](UINT w, UINT h, HBITMAP* outBmp) -> HRESULT {
        const FormatDescriptor* activeDesc = desc_;
        if (!filePath_.empty()) {
            const wchar_t* dot = wcsrchr(filePath_.c_str(), L'.');
            if (dot) {
                const FormatDescriptor* extDesc = FormatRegistry::FindByExtension(dot);
                if (extDesc) activeDesc = extDesc;
            }
        } else if (stream_) {
            STATSTG stat{};
            if (SUCCEEDED(stream_->Stat(&stat, STATFLAG_DEFAULT)) && stat.pwcsName) {
                const wchar_t* dot = wcsrchr(stat.pwcsName, L'.');
                if (dot) {
                    const FormatDescriptor* extDesc = FormatRegistry::FindByExtension(dot);
                    if (extDesc) activeDesc = extDesc;
                }
                CoTaskMemFree(stat.pwcsName);
            }
        }

        if (!activeDesc || !activeDesc->renderThumbnail) return E_NOTIMPL;
        if (stream_) {
            LARGE_INTEGER zero{};
            stream_->Seek(zero, STREAM_SEEK_SET, nullptr);
        }
        UINT edge = (std::max)(w, h);
        return SafeInvokeThumbnailRenderer(activeDesc->renderThumbnail, filePath_.c_str(), stream_.Get(), edge, outBmp);
    });

    host_.Refresh();
    if (!filePath_.empty()) {
        host_.StartWatchingFile(filePath_, nullptr);
    }
    host_.Show(SW_SHOW);
    return S_OK;
}

HRESULT UniversalPreviewHandler::Unload() {
    host_.Destroy();
    stream_.Reset();
    filePath_.clear();
    parent_ = nullptr;
    frame_.Reset();
    site_.Reset();
    return S_OK;
}

HRESULT UniversalPreviewHandler::SetFocus() {
    HWND h = host_.GetHwnd();
    if (h) {
        HWND child = ::GetWindow(h, GW_CHILD);
        if (child) {
            ::SetFocus(child);
        } else {
            ::SetFocus(h);
        }
        return S_OK;
    }
    return E_FAIL;
}

HRESULT UniversalPreviewHandler::QueryFocus(HWND* hwnd) {
    if (!hwnd) return E_POINTER;
    *hwnd = ::GetFocus();
    return S_OK;
}

HRESULT UniversalPreviewHandler::TranslateAccelerator(MSG* msg) {
    if (frame_ && msg) {
        return frame_->TranslateAccelerator(msg);
    }
    return S_FALSE;
}

HRESULT UniversalPreviewHandler::GetWindow(HWND* hwnd) {
    if (!hwnd) return E_POINTER;
    *hwnd = host_.GetHwnd();
    return *hwnd ? S_OK : E_FAIL;
}

HRESULT UniversalPreviewHandler::ContextSensitiveHelp(BOOL) {
    return E_NOTIMPL;
}

HRESULT UniversalPreviewHandler::SetSite(IUnknown* pUnkSite) {
    site_ = pUnkSite;
    frame_.Reset();
    if (site_) {
        site_->QueryInterface(IID_PPV_ARGS(&frame_));
    }
    return S_OK;
}

HRESULT UniversalPreviewHandler::GetSite(REFIID riid, void** ppvSite) {
    if (!ppvSite) return E_POINTER;
    *ppvSite = nullptr;
    if (!site_) return E_FAIL;
    return site_->QueryInterface(riid, ppvSite);
}

// â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€
// Universal Class Factory
// â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€
class UniversalClassFactory final : public IClassFactory {
  public:
    UniversalClassFactory(const FormatDescriptor* desc, bool isThumbnail)
        : refs_(1), desc_(desc), isThumbnail_(isThumbnail) {
        InterlockedIncrement(&g_objects);
    }
    ~UniversalClassFactory() { InterlockedDecrement(&g_objects); }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        *ppv = nullptr;
        if (riid == IID_IUnknown || riid == IID_IClassFactory) {
            *ppv = static_cast<IClassFactory*>(this);
        } else {
            return E_NOINTERFACE;
        }
        AddRef();
        return S_OK;
    }

    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&refs_); }

    ULONG STDMETHODCALLTYPE Release() override {
        ULONG n = InterlockedDecrement(&refs_);
        if (!n) delete this;
        return n;
    }

    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown* outer, REFIID riid, void** ppv) override {
        if (outer) return CLASS_E_NOAGGREGATION;
        if (!desc_) return CLASS_E_CLASSNOTAVAILABLE;

        if (isThumbnail_) {
            auto* p = new (std::nothrow) UniversalThumbnailProvider(desc_);
            if (!p) return E_OUTOFMEMORY;
            HRESULT hr = p->QueryInterface(riid, ppv);
            p->Release();
            return hr;
        } else {
            auto* p = new (std::nothrow) UniversalPreviewHandler(desc_);
            if (!p) return E_OUTOFMEMORY;
            HRESULT hr = p->QueryInterface(riid, ppv);
            p->Release();
            return hr;
        }
    }

    HRESULT STDMETHODCALLTYPE LockServer(BOOL lock) override {
        if (lock)
            InterlockedIncrement(&g_locks);
        else
            InterlockedDecrement(&g_locks);
        return S_OK;
    }

  private:
    LONG refs_{1};
    const FormatDescriptor* desc_;
    bool isThumbnail_;
};

} // namespace ShellThumbs

#pragma comment(linker, "/export:DllGetClassObject=FastSvgDllGetClassObject,PRIVATE")
#pragma comment(linker, "/export:DllCanUnloadNow=FastSvgDllCanUnloadNow,PRIVATE")

extern "C" HRESULT WINAPI FastSvgDllGetClassObject(REFCLSID clsid, REFIID riid, void** ppv) {
    if (!ppv) return E_POINTER;
    *ppv = nullptr;

    bool isThumbnail = false;
    const ShellThumbs::FormatDescriptor* desc = ShellThumbs::FormatRegistry::FindByClsid(clsid, isThumbnail);

    if (!desc) return CLASS_E_CLASSNOTAVAILABLE;

    auto* f = new (std::nothrow) ShellThumbs::UniversalClassFactory(desc, isThumbnail);
    if (!f) return E_OUTOFMEMORY;
    HRESULT hr = f->QueryInterface(riid, ppv);
    f->Release();
    return hr;
}

extern "C" HRESULT WINAPI FastSvgDllCanUnloadNow() {
    // Shell extensions with registered Win32 window classes, D3D11/Direct2D pipelines,
    // and COM runtime state must never be unmapped on idle CoFreeUnusedLibraries
    // to prevent crashes in host processes (Photoshop, File Explorer, prevhost, etc.).
    return S_FALSE;
}
