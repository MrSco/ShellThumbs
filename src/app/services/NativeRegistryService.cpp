// SPDX-License-Identifier: MIT
// NativeRegistryService.cpp: Implements HKCU Windows Shell registration (IThumbnailProvider /
// IPreviewHandler), third-party conflict detection, Explorer thumbcache invalidation, and
// persistent engine settings under HKCU\Software\ShellThumbs.
#include "NativeRegistryService.h"
#include <appmodel.h>
#include <shlobj.h>
#include <tlhelp32.h>
#include <shlwapi.h>
#include <compressapi.h>
#include <filesystem>
#include <algorithm>
#include <fstream>
#include <sstream>
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>

#include "../common/CodeExtensions.h"
#include "../common/FormatRegistry.h"

#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "cabinet.lib")

namespace ShellThumbs {

namespace {
const wchar_t* const ITHUMB = L"{E357FCCD-A995-4576-B01F-234630154E96}";
const wchar_t* const IPREV = L"{8895B1C6-B41F-4C1C-A562-0D564250836F}";
// A preview host process of our own. The one Windows shares out (6d2b5079-...) also runs other programs' previewers,
// which might not work once ours has given up its rights (see EnterSandbox in UniversalHandlers.cpp).
const wchar_t* const APPID = L"{7e3405d6-e76f-4876-a92f-fc40111e9e3c}";
const wchar_t* const IEXTRACT = L"{BB2E617C-0920-11D1-9A0B-00C04FC2D6C1}";
const wchar_t* const CODE_CLSID = L"{643A221C-644D-4318-8703-0671D4D47C8F}";
const wchar_t* const MD_CLSID = L"{73EE184C-5E9C-409E-A2EB-574B44B31FD6}";
constexpr int CMD_EXPLORER_REFRESH = 41504;

constexpr const wchar_t* DEFAULT_SETTINGS_SUBKEY = L"Software\\ShellThumbs\\Settings";

std::wstring& SettingsSubkeyStorage() {
    static std::wstring s_subkey = DEFAULT_SETTINGS_SUBKEY;
    return s_subkey;
}

const wchar_t* const s_mdExtensions[] = {L".md",   L".markdown", L".mdown",  L".mkd", L".mkdn",
                                         L".mdwn", L".mdtxt",    L".mdtext", L".rmd"};

bool EqualIgnoreCase(const std::wstring& a, const std::wstring& b) {
    if (a.size() != b.size()) return false;
    return _wcsicmp(a.c_str(), b.c_str()) == 0;
}

bool IsRunningPackaged() {
    UINT32 len = 0;
    return GetCurrentPackageFullName(&len, nullptr) == ERROR_INSUFFICIENT_BUFFER;
}

bool GetPackagedHandlerEnabled(const std::wstring& valueName, bool defaultVal = true) {
    HKEY hKey = nullptr;
    std::wstring subkey = SettingsSubkeyStorage() + L"\\PackagedHandlers";
    if (RegOpenKeyExW(HKEY_CURRENT_USER, subkey.c_str(), 0, KEY_READ, &hKey) != ERROR_SUCCESS) {
        return defaultVal;
    }
    DWORD val = defaultVal ? 1 : 0;
    DWORD type = 0;
    DWORD size = sizeof(val);
    LONG rc = RegQueryValueExW(hKey, valueName.c_str(), nullptr, &type, reinterpret_cast<BYTE*>(&val), &size);
    RegCloseKey(hKey);
    if (rc == ERROR_SUCCESS && type == REG_DWORD) {
        return val != 0;
    }
    return defaultVal;
}

const wchar_t* PackagedCodeGroupKey(CodeGroup group) {
    switch (group) {
    case CodeGroup::Programming:
        return L"CodeGroup_Programming";
    case CodeGroup::ShellScripts:
        return L"CodeGroup_ShellScripts";
    case CodeGroup::ConfigData:
        return L"CodeGroup_ConfigData";
    }
    return L"CodeGroup_Programming";
}

void SetPackagedHandlerEnabled(const std::wstring& valueName, bool enabled) {
    HKEY hKey = nullptr;
    std::wstring subkey = SettingsSubkeyStorage() + L"\\PackagedHandlers";
    if (RegCreateKeyExW(HKEY_CURRENT_USER, subkey.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &hKey, nullptr) ==
        ERROR_SUCCESS) {
        DWORD val = enabled ? 1 : 0;
        RegSetValueExW(hKey, valueName.c_str(), 0, REG_DWORD, reinterpret_cast<const BYTE*>(&val), sizeof(val));
        RegCloseKey(hKey);
    }
}

bool StartsWithIgnoreCase(const std::wstring& str, const std::wstring& prefix) {
    if (str.size() < prefix.size()) return false;
    return _wcsnicmp(str.c_str(), prefix.c_str(), prefix.size()) == 0;
}

void TerminateProcessesByName(const wchar_t* exeName) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (EqualIgnoreCase(pe.szExeFile, exeName)) {
                HANDLE hProc = OpenProcess(PROCESS_TERMINATE, FALSE, pe.th32ProcessID);
                if (hProc) {
                    TerminateProcess(hProc, 0);
                    CloseHandle(hProc);
                }
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
}

bool ExtractEmbeddedDll(const std::filesystem::path& targetDll) {
    HMODULE hMod = GetModuleHandleW(NULL);
    HRSRC hRes = FindResourceW(hMod, MAKEINTRESOURCEW(100), MAKEINTRESOURCEW(10));
    if (!hRes) return false;

    DWORD resSize = SizeofResource(hMod, hRes);
    HGLOBAL hGlobal = LoadResource(hMod, hRes);
    if (!hGlobal || resSize == 0) return false;

    const auto* rawData = static_cast<const uint8_t*>(LockResource(hGlobal));
    if (!rawData) return false;

    std::vector<uint8_t> decompressed;
    const uint8_t* pData = rawData;
    DWORD dllSize = resSize;

    // Support LZMS-compressed payload ("STLZ" + uint32_t originalSize + compressed bytes)
    if (resSize > 8 && std::memcmp(rawData, "STLZ", 4) == 0) {
        uint32_t origSize = 0;
        std::memcpy(&origSize, rawData + 4, sizeof(origSize));
        if (origSize == 0 || origSize > 64 * 1024 * 1024) return false;

        DECOMPRESSOR_HANDLE hDecomp = nullptr;
        if (!CreateDecompressor(COMPRESS_ALGORITHM_LZMS, nullptr, &hDecomp)) return false;

        decompressed.resize(origSize);
        SIZE_T outSize = 0;
        BOOL ok = Decompress(hDecomp, rawData + 8, resSize - 8, decompressed.data(), origSize, &outSize);
        CloseDecompressor(hDecomp);
        if (!ok || outSize != origSize) return false;

        pData = decompressed.data();
        dllSize = origSize;
    }

    std::error_code ec;
    if (std::filesystem::exists(targetDll, ec) && std::filesystem::file_size(targetDll, ec) == dllSize) {
        HANDLE hExisting = CreateFileW(targetDll.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                                       FILE_ATTRIBUTE_NORMAL, NULL);
        if (hExisting != INVALID_HANDLE_VALUE) {
            std::vector<uint8_t> existingBytes(dllSize);
            DWORD readBytes = 0;
            BOOL ok = ReadFile(hExisting, existingBytes.data(), dllSize, &readBytes, NULL);
            CloseHandle(hExisting);
            if (ok && readBytes == dllSize && std::memcmp(existingBytes.data(), pData, dllSize) == 0) {
                return true;
            }
        }
    }

    // Kill stale surrogate hosts locking the DLL
    TerminateProcessesByName(L"prevhost.exe");
    TerminateProcessesByName(L"dllhost.exe");
    Sleep(50);

    HANDLE hFile = CreateFileW(targetDll.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile == INVALID_HANDLE_VALUE) {
        std::wstring oldName = L"ShellThumbs." + std::to_wstring(GetTickCount64()) + L".old";
        std::filesystem::path oldDll = targetDll.parent_path() / oldName;
        if (MoveFileExW(targetDll.c_str(), oldDll.c_str(), MOVEFILE_REPLACE_EXISTING)) {
            hFile = CreateFileW(targetDll.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
            if (!DeleteFileW(oldDll.c_str())) {
                MoveFileExW(oldDll.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
            }
        }
    }

    if (hFile != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(hFile, pData, dllSize, &written, NULL);
        CloseHandle(hFile);
        return (written == dllSize);
    }
    return false;
}
} // namespace

// Extracts the embedded ShellThumbs.dll (RCDATA 100) next to ShellThumbs.exe if missing or outdated.
std::wstring NativeRegistryService::GetTargetDllPath() {
    wchar_t localApp[MAX_PATH];
    if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA, NULL, 0, localApp))) {
        std::filesystem::path targetDir = std::filesystem::path(localApp) / L"ShellThumbs";
        std::error_code ec;
        std::filesystem::create_directories(targetDir, ec);
        std::filesystem::path targetDll = targetDir / L"ShellThumbs.dll";

        // 1. Check embedded DLL inside ShellThumbs.exe first (self-contained single-file deployment)
        if (ExtractEmbeddedDll(targetDll)) {
            return targetDll.wstring();
        }

        // 2. Search for built DLL in release or x64/Release relative to current module
        wchar_t modPath[MAX_PATH];
        GetModuleFileNameW(NULL, modPath, MAX_PATH);
        std::filesystem::path cur = std::filesystem::path(modPath).parent_path();
        std::filesystem::path foundDll;

        for (int i = 0; i < 5; ++i) {
            std::filesystem::path c1 = cur / L"release" / L"ShellThumbs.dll";
            if (std::filesystem::exists(c1, ec)) {
                foundDll = c1;
                break;
            }
            std::filesystem::path c2 = cur / L"x64" / L"Release" / L"ShellThumbs.dll";
            if (std::filesystem::exists(c2, ec)) {
                foundDll = c2;
                break;
            }
            std::filesystem::path c3 = cur / L"ShellThumbs.dll";
            if (std::filesystem::exists(c3, ec) && c3 != targetDll) {
                foundDll = c3;
                break;
            }
            if (!cur.has_parent_path() || cur == cur.parent_path()) break;
            cur = cur.parent_path();
        }

        if (!foundDll.empty()) {
            bool needsCopy = !std::filesystem::exists(targetDll, ec);
            if (!needsCopy) {
                auto timeFound = std::filesystem::last_write_time(foundDll, ec);
                auto timeTarget = std::filesystem::last_write_time(targetDll, ec);
                if (timeFound != timeTarget ||
                    std::filesystem::file_size(foundDll, ec) != std::filesystem::file_size(targetDll, ec)) {
                    needsCopy = true;
                }
            }
            if (needsCopy) {
                // Kill stale surrogate hosts locking the DLL
                TerminateProcessesByName(L"prevhost.exe");
                TerminateProcessesByName(L"dllhost.exe");
                Sleep(100);

                if (!CopyFileW(foundDll.c_str(), targetDll.c_str(), FALSE)) {
                    // If locked, perform atomic swap via rename
                    std::filesystem::path oldDll = targetDir / L"ShellThumbs.old";
                    DeleteFileW(oldDll.c_str());
                    if (MoveFileExW(targetDll.c_str(), oldDll.c_str(), MOVEFILE_REPLACE_EXISTING)) {
                        CopyFileW(foundDll.c_str(), targetDll.c_str(), FALSE);
                        DeleteFileW(oldDll.c_str());
                    }
                }
            }
        }
        return targetDll.wstring();
    }
    return L"";
}

bool NativeRegistryService::SetRegString(HKEY root, const std::wstring& subkey, const wchar_t* valueName,
                                         const std::wstring& value) {
    HKEY hKey = NULL;
    if (RegCreateKeyExW(root, subkey.c_str(), 0, NULL, REG_OPTION_NON_VOLATILE, KEY_WRITE, NULL, &hKey, NULL) ==
        ERROR_SUCCESS) {
        RegSetValueExW(hKey, valueName, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
                       static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
        RegCloseKey(hKey);
        return true;
    }
    return false;
}

bool NativeRegistryService::SetRegDword(HKEY root, const std::wstring& subkey, const wchar_t* valueName, DWORD value) {
    HKEY hKey = NULL;
    if (RegCreateKeyExW(root, subkey.c_str(), 0, NULL, REG_OPTION_NON_VOLATILE, KEY_WRITE, NULL, &hKey, NULL) ==
        ERROR_SUCCESS) {
        RegSetValueExW(hKey, valueName, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&value), sizeof(DWORD));
        RegCloseKey(hKey);
        return true;
    }
    return false;
}

namespace {
void DeleteRegValue(const std::wstring& subkey, const wchar_t* valueName) {
    RegDeleteKeyValueW(HKEY_CURRENT_USER, subkey.c_str(), valueName);
}
} // namespace

// Points a preview handler at our host, with Windows' protections on: the low-integrity sandbox, and the question it
// asks before previewing a downloaded file. The original ShellThumbs switched both off for code and Markdown.
void NativeRegistryService::UseOwnPreviewHost(const std::wstring& clsidKey) {
    const std::wstring appKey = L"Software\\Classes\\AppID\\" + std::wstring(APPID);
    wchar_t sys[MAX_PATH]{};
    GetSystemDirectoryW(sys, MAX_PATH);
    SetRegString(HKEY_CURRENT_USER, appKey, nullptr, L"ShellThumbs Preview Host");
    SetRegString(HKEY_CURRENT_USER, appKey, L"DllSurrogate", std::wstring(sys) + L"\\prevhost.exe");
    SetRegString(HKEY_CURRENT_USER, clsidKey, L"AppID", APPID);
    DeleteRegValue(clsidKey, L"DisableLowILProcessIsolation");
    DeleteRegValue(clsidKey, L"AutomaticallyPreviewUntrustedFiles");
}

std::wstring NativeRegistryService::GetRegString(HKEY root, const std::wstring& subkey, const wchar_t* valueName) {
    HKEY hKey = NULL;
    std::wstring result;
    if (RegOpenKeyExW(root, subkey.c_str(), 0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        wchar_t buf[512] = {0};
        DWORD bufSize = sizeof(buf);
        DWORD type = 0;
        if (RegQueryValueExW(hKey, valueName, NULL, &type, reinterpret_cast<BYTE*>(buf), &bufSize) == ERROR_SUCCESS &&
            type == REG_SZ) {
            result = buf;
        }
        RegCloseKey(hKey);
    }
    return result;
}

void NativeRegistryService::DeleteSubKeyTree(HKEY root, const std::wstring& subkey) {
    RegDeleteTreeW(root, subkey.c_str());
}

void NativeRegistryService::RefreshFormatState(FormatItemState& fmt) {
    if (IsRunningPackaged()) {
        bool thumbOk = fmt.supportsThumbnail && !fmt.thumbnailClsid.empty() &&
                       GetPackagedHandlerEnabled(L"Thumb_" + fmt.extension, true);
        bool prevOk = fmt.supportsPreview && !fmt.previewClsid.empty() &&
                      GetPackagedHandlerEnabled(L"Prev_" + fmt.extension, true);
        fmt.thumbnailEnabled = thumbOk;
        fmt.previewEnabled = prevOk;
        fmt.isEnabled = (fmt.supportsThumbnail && thumbOk) || (fmt.supportsPreview && prevOk);
        return;
    }
    bool thumbOk = false;
    if (fmt.supportsThumbnail && !fmt.thumbnailClsid.empty()) {
        std::wstring key = fmt.extension + L"\\ShellEx\\" + ITHUMB;
        std::wstring val = GetRegString(HKEY_CURRENT_USER, L"Software\\Classes\\" + key);
        thumbOk = EqualIgnoreCase(val, fmt.thumbnailClsid);
    }
    bool prevOk = false;
    if (fmt.supportsPreview && !fmt.previewClsid.empty()) {
        std::wstring key = fmt.extension + L"\\ShellEx\\" + IPREV;
        std::wstring val = GetRegString(HKEY_CURRENT_USER, L"Software\\Classes\\" + key);
        prevOk = EqualIgnoreCase(val, fmt.previewClsid);

        if (!prevOk) {
            if (EqualIgnoreCase(fmt.extension, L".bat")) {
                val = GetRegString(HKEY_CURRENT_USER, L"Software\\Classes\\batfile\\ShellEx\\" + std::wstring(IPREV));
                prevOk = EqualIgnoreCase(val, fmt.previewClsid);
            } else if (EqualIgnoreCase(fmt.extension, L".cmd")) {
                val = GetRegString(HKEY_CURRENT_USER, L"Software\\Classes\\cmdfile\\ShellEx\\" + std::wstring(IPREV));
                prevOk = EqualIgnoreCase(val, fmt.previewClsid);
            } else if (EqualIgnoreCase(fmt.extension, L".ps1")) {
                val = GetRegString(HKEY_CURRENT_USER,
                                   L"Software\\Classes\\Microsoft.PowerShellScript.1\\ShellEx\\" + std::wstring(IPREV));
                prevOk = EqualIgnoreCase(val, fmt.previewClsid);
            }
        }
    }
    fmt.thumbnailEnabled = thumbOk;
    fmt.previewEnabled = prevOk;
    fmt.isEnabled = (fmt.supportsThumbnail && thumbOk) || (fmt.supportsPreview && prevOk);
}

bool NativeRegistryService::HasExternalThumbnailProvider(const std::wstring& ext, const std::wstring& ourClsid) {
    std::wstring thumbClsid = GetRegString(HKEY_CURRENT_USER, L"Software\\Classes\\" + ext + L"\\ShellEx\\" + ITHUMB);
    if (thumbClsid.empty()) {
        thumbClsid = GetRegString(HKEY_CLASSES_ROOT, ext + L"\\ShellEx\\" + ITHUMB);
    }
    if (thumbClsid.empty()) {
        thumbClsid = GetRegString(HKEY_LOCAL_MACHINE, L"Software\\Classes\\" + ext + L"\\ShellEx\\" + ITHUMB);
    }
    if (thumbClsid.empty()) {
        for (const auto& pid : QueryProgIds(ext)) {
            thumbClsid = GetRegString(HKEY_CLASSES_ROOT, pid + L"\\ShellEx\\" + ITHUMB);
            if (!thumbClsid.empty()) break;
        }
    }
    return (!thumbClsid.empty() && !EqualIgnoreCase(thumbClsid, ourClsid));
}

std::vector<std::wstring> NativeRegistryService::QueryProgIds(const std::wstring& ext) {
    std::vector<std::wstring> pids;
    auto check = [&](HKEY root, const std::wstring& subkey, const wchar_t* valName) {
        std::wstring val = GetRegString(root, subkey, valName);
        if (!val.empty() && std::find(pids.begin(), pids.end(), val) == pids.end()) {
            pids.push_back(val);
        }
    };
    check(HKEY_CURRENT_USER, L"Software\\Classes\\" + ext, nullptr);
    check(HKEY_CLASSES_ROOT, ext, nullptr);
    check(HKEY_LOCAL_MACHINE, L"Software\\Classes\\" + ext, nullptr);
    check(HKEY_CURRENT_USER,
          L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FileExts\\" + ext + L"\\UserChoice", L"ProgId");
    return pids;
}

bool NativeRegistryService::IsOurClsid(const std::wstring& clsid) {
    if (clsid.empty()) return false;

    static const std::vector<std::wstring> kKnownClsids = []() {
        std::vector<std::wstring> list = {
            CODE_CLSID,
            MD_CLSID,
            L"{750C98DD-2D94-41B5-87B7-E194C4B83C87}", // CodeThumb (legacy)
            L"{8125F245-CA1E-11D5-A7EE-009027932721}", // DelcamLegacy
            L"{F766A489-3DB4-418B-BAE0-1F1CA14C542F}", // 3dsLegacy
        };
        auto guidToStr = [](const GUID& g) -> std::wstring {
            wchar_t buf[40]{};
            StringFromGUID2(g, buf, ARRAYSIZE(buf));
            return std::wstring(buf);
        };
        for (const auto& d : FormatRegistry::GetAllFormats()) {
            if (d.clsidThumbnail != CLSID_NULL) list.push_back(guidToStr(d.clsidThumbnail));
            if (d.clsidPreview != CLSID_NULL) list.push_back(guidToStr(d.clsidPreview));
        }
        return list;
    }();

    for (const auto& known : kKnownClsids) {
        if (EqualIgnoreCase(clsid, known)) return true;
    }

    std::wstring inproc = GetRegString(HKEY_CURRENT_USER, L"Software\\Classes\\CLSID\\" + clsid + L"\\InprocServer32");
    return (!inproc.empty() && inproc.find(L"ShellThumbs") != std::wstring::npos);
}

void NativeRegistryService::CleanAllOurProgIdShellEx() {
    HKEY hClasses = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Classes", 0, KEY_READ, &hClasses) != ERROR_SUCCESS) {
        return;
    }

    std::vector<std::wstring> subkeysToScan;
    wchar_t nameBuf[256];
    DWORD index = 0;
    DWORD nameLen = sizeof(nameBuf) / sizeof(nameBuf[0]);
    while (RegEnumKeyExW(hClasses, index++, nameBuf, &nameLen, NULL, NULL, NULL, NULL) == ERROR_SUCCESS) {
        subkeysToScan.push_back(nameBuf);
        nameLen = sizeof(nameBuf) / sizeof(nameBuf[0]);
    }
    RegCloseKey(hClasses);

    for (const auto& name : subkeysToScan) {
        if (name == L"*" || name.empty()) continue;

        // Check ShellEx: only remove handlers owned by ShellThumbs (IsOurClsid)
        for (const auto& sxName : {L"ShellEx", L"shellex"}) {
            std::wstring base = L"Software\\Classes\\" + name + L"\\" + sxName + L"\\";
            std::wstring tVal = GetRegString(HKEY_CURRENT_USER, base + ITHUMB);
            if (!tVal.empty() && IsOurClsid(tVal)) {
                DeleteSubKeyTree(HKEY_CURRENT_USER, base + ITHUMB);
            }
            std::wstring pVal = GetRegString(HKEY_CURRENT_USER, base + IPREV);
            if (!pVal.empty() && IsOurClsid(pVal)) {
                DeleteSubKeyTree(HKEY_CURRENT_USER, base + IPREV);
            }
            std::wstring eVal = GetRegString(HKEY_CURRENT_USER, base + IEXTRACT);
            if (!eVal.empty() && IsOurClsid(eVal)) {
                DeleteSubKeyTree(HKEY_CURRENT_USER, base + IEXTRACT);
            }
        }

        if (name.rfind(L"CLSID\\", 0) == 0 || (!name.empty() && name.front() == L'{')) {
            std::wstring clsid = name;
            if (clsid.rfind(L"CLSID\\", 0) == 0) clsid = clsid.substr(6);
            if (IsOurClsid(clsid)) {
                DeleteSubKeyTree(HKEY_CURRENT_USER, L"Software\\Classes\\CLSID\\" + clsid);
            }
        }
    }

    HKEY hPh = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\PreviewHandlers", 0,
                      KEY_READ | KEY_WRITE, &hPh) == ERROR_SUCCESS) {
        std::vector<std::wstring> valsToDelete;
        wchar_t valBuf[256];
        DWORD valIndex = 0;
        DWORD valLen = sizeof(valBuf) / sizeof(valBuf[0]);
        while (RegEnumValueW(hPh, valIndex++, valBuf, &valLen, NULL, NULL, NULL, NULL) == ERROR_SUCCESS) {
            if (IsOurClsid(valBuf)) {
                valsToDelete.push_back(valBuf);
            }
            valLen = sizeof(valBuf) / sizeof(valBuf[0]);
        }
        for (const auto& v : valsToDelete) {
            RegDeleteValueW(hPh, v.c_str());
        }
        RegCloseKey(hPh);
    }
}

bool NativeRegistryService::IsCodeFormatsEnabled() {
    if (IsRunningPackaged()) {
        return GetPackagedHandlerEnabled(L"CodePreview", true);
    }
    std::wstring cur = GetRegString(HKEY_CURRENT_USER, L"Software\\Classes\\SystemFileAssociations\\.cpp\\ShellEx\\" +
                                                           std::wstring(IPREV));
    if (EqualIgnoreCase(cur, CODE_CLSID)) return true;
    cur = GetRegString(HKEY_CURRENT_USER, L"Software\\Classes\\.cpp\\ShellEx\\" + std::wstring(IPREV));
    if (EqualIgnoreCase(cur, CODE_CLSID)) return true;
    cur = GetRegString(HKEY_CURRENT_USER, L"Software\\Classes\\.py\\ShellEx\\" + std::wstring(IPREV));
    if (EqualIgnoreCase(cur, CODE_CLSID)) return true;
    return false;
}

void NativeRegistryService::SetCodeFormatsEnabled(bool enable) {
    if (IsRunningPackaged()) {
        SetPackagedHandlerEnabled(L"CodeGroup_Programming", enable);
        SetPackagedHandlerEnabled(L"CodeGroup_ShellScripts", enable);
        SetPackagedHandlerEnabled(L"CodeGroup_ConfigData", enable);
        SetPackagedHandlerEnabled(L"CodePreview", enable);
        return;
    }
    std::wstring targetDll = GetTargetDllPath();
    if (enable) {
        std::wstring cKey = L"Software\\Classes\\CLSID\\" + std::wstring(CODE_CLSID);
        SetRegString(HKEY_CURRENT_USER, cKey, nullptr, L"ShellThumbs Code Preview Handler");
        SetRegString(HKEY_CURRENT_USER, cKey, L"DisplayName", L"ShellThumbs Code Preview Handler");
        UseOwnPreviewHost(cKey);
        SetRegString(HKEY_CURRENT_USER, cKey + L"\\InprocServer32", nullptr, targetDll);
        SetRegString(HKEY_CURRENT_USER, cKey + L"\\InprocServer32", L"ThreadingModel", L"Both");
        SetRegString(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\PreviewHandlers", CODE_CLSID,
                     L"ShellThumbs Code Preview Handler");

        std::wstring mKey = L"Software\\Classes\\CLSID\\" + std::wstring(MD_CLSID);
        SetRegString(HKEY_CURRENT_USER, mKey, nullptr, L"ShellThumbs Markdown Preview Handler");
        SetRegString(HKEY_CURRENT_USER, mKey, L"DisplayName", L"ShellThumbs Markdown Preview Handler");
        UseOwnPreviewHost(mKey);
        SetRegString(HKEY_CURRENT_USER, mKey + L"\\InprocServer32", nullptr, targetDll);
        SetRegString(HKEY_CURRENT_USER, mKey + L"\\InprocServer32", L"ThreadingModel", L"Both");
        SetRegString(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\PreviewHandlers", MD_CLSID,
                     L"ShellThumbs Markdown Preview Handler");

        for (const auto* ce : s_codeExtensions) {
            SetRegString(HKEY_CURRENT_USER, L"Software\\Classes\\" + std::wstring(ce) + L"\\ShellEx\\" + IPREV, nullptr,
                         CODE_CLSID);
            SetRegString(HKEY_CURRENT_USER,
                         L"Software\\Classes\\SystemFileAssociations\\" + std::wstring(ce) + L"\\ShellEx\\" + IPREV,
                         nullptr, CODE_CLSID);

            // Override dedicated non-AppX ProgID preview handlers (e.g. batfile, cmdfile, inifile)
            // when Windows registers a built-in handler (like Windows TXT Previewer) on the ProgID itself.
            for (const auto& progId : QueryProgIds(ce)) {
                if (progId.empty() || progId.rfind(L"AppX", 0) == 0 || progId.rfind(L"Applications\\", 0) == 0)
                    continue;
                std::wstring existing = GetRegString(HKEY_CLASSES_ROOT, progId + L"\\ShellEx\\" + IPREV);
                if (!existing.empty() && !EqualIgnoreCase(existing, CODE_CLSID)) {
                    SetRegString(HKEY_CURRENT_USER, L"Software\\Classes\\" + progId + L"\\ShellEx\\" + IPREV, nullptr,
                                 CODE_CLSID);
                }
            }
        }

        for (const auto* me : s_mdExtensions) {
            SetRegString(HKEY_CURRENT_USER, L"Software\\Classes\\" + std::wstring(me) + L"\\ShellEx\\" + IPREV, nullptr,
                         MD_CLSID);
            SetRegString(HKEY_CURRENT_USER,
                         L"Software\\Classes\\SystemFileAssociations\\" + std::wstring(me) + L"\\ShellEx\\" + IPREV,
                         nullptr, MD_CLSID);
        }
    } else {
        for (const auto* ce : s_codeExtensions) {
            DeleteSubKeyTree(HKEY_CURRENT_USER, L"Software\\Classes\\" + std::wstring(ce) + L"\\ShellEx\\" + IPREV);
            DeleteSubKeyTree(HKEY_CURRENT_USER, L"Software\\Classes\\SystemFileAssociations\\" + std::wstring(ce) +
                                                    L"\\ShellEx\\" + IPREV);
            for (const auto& progId : QueryProgIds(ce)) {
                if (progId.empty() || progId.rfind(L"AppX", 0) == 0) continue;
                std::wstring cur =
                    GetRegString(HKEY_CURRENT_USER, L"Software\\Classes\\" + progId + L"\\ShellEx\\" + IPREV);
                if (EqualIgnoreCase(cur, CODE_CLSID)) {
                    DeleteSubKeyTree(HKEY_CURRENT_USER, L"Software\\Classes\\" + progId + L"\\ShellEx\\" + IPREV);
                }
            }
        }

        for (const auto* me : s_mdExtensions) {
            DeleteSubKeyTree(HKEY_CURRENT_USER, L"Software\\Classes\\" + std::wstring(me) + L"\\ShellEx\\" + IPREV);
            DeleteSubKeyTree(HKEY_CURRENT_USER, L"Software\\Classes\\SystemFileAssociations\\" + std::wstring(me) +
                                                    L"\\ShellEx\\" + IPREV);
        }

        DeleteSubKeyTree(HKEY_CURRENT_USER, L"Software\\Classes\\CLSID\\" + std::wstring(CODE_CLSID));
        DeleteSubKeyTree(HKEY_CURRENT_USER, L"Software\\Classes\\CLSID\\" + std::wstring(MD_CLSID));

        HKEY hPh = NULL;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\PreviewHandlers", 0,
                          KEY_SET_VALUE, &hPh) == ERROR_SUCCESS) {
            RegDeleteValueW(hPh, CODE_CLSID);
            RegDeleteValueW(hPh, MD_CLSID);
            RegCloseKey(hPh);
        }
    }
}

bool NativeRegistryService::IsCodeGroupEnabled(CodeGroup group) {
    if (IsRunningPackaged()) {
        return GetPackagedHandlerEnabled(PackagedCodeGroupKey(group), true);
    }
    const wchar_t* probeExt = L".cpp";
    if (group == CodeGroup::ShellScripts)
        probeExt = L".sh";
    else if (group == CodeGroup::ConfigData)
        probeExt = L".json";
    std::wstring val =
        GetRegString(HKEY_CURRENT_USER, L"Software\\Classes\\" + std::wstring(probeExt) + L"\\ShellEx\\" + IPREV);
    return EqualIgnoreCase(val, CODE_CLSID);
}

void NativeRegistryService::SetCodeGroupEnabled(CodeGroup group, bool enable) {
    if (IsRunningPackaged()) {
        SetPackagedHandlerEnabled(PackagedCodeGroupKey(group), enable);
        const bool anyCode = IsCodeGroupEnabled(CodeGroup::Programming) ||
                             IsCodeGroupEnabled(CodeGroup::ShellScripts) || IsCodeGroupEnabled(CodeGroup::ConfigData);
        SetPackagedHandlerEnabled(L"CodePreview", anyCode);
        return;
    }
    std::wstring targetDll = GetTargetDllPath();
    if (enable) {
        std::wstring cKey = L"Software\\Classes\\CLSID\\" + std::wstring(CODE_CLSID);
        SetRegString(HKEY_CURRENT_USER, cKey, nullptr, L"ShellThumbs Code Preview Handler");
        SetRegString(HKEY_CURRENT_USER, cKey, L"DisplayName", L"ShellThumbs Code Preview Handler");
        UseOwnPreviewHost(cKey);
        SetRegString(HKEY_CURRENT_USER, cKey + L"\\InprocServer32", nullptr, targetDll);
        SetRegString(HKEY_CURRENT_USER, cKey + L"\\InprocServer32", L"ThreadingModel", L"Both");
        SetRegString(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\PreviewHandlers", CODE_CLSID,
                     L"ShellThumbs Code Preview Handler");

        for (const auto* ce : s_codeExtensions) {
            if (GetCodeExtensionGroup(ce) != group) continue;
            SetRegString(HKEY_CURRENT_USER, L"Software\\Classes\\" + std::wstring(ce) + L"\\ShellEx\\" + IPREV, nullptr,
                         CODE_CLSID);
            SetRegString(HKEY_CURRENT_USER,
                         L"Software\\Classes\\SystemFileAssociations\\" + std::wstring(ce) + L"\\ShellEx\\" + IPREV,
                         nullptr, CODE_CLSID);
            for (const auto& progId : QueryProgIds(ce)) {
                if (progId.empty() || progId.rfind(L"AppX", 0) == 0 || progId.rfind(L"Applications\\", 0) == 0)
                    continue;
                std::wstring existing = GetRegString(HKEY_CLASSES_ROOT, progId + L"\\ShellEx\\" + IPREV);
                if (!existing.empty() && !EqualIgnoreCase(existing, CODE_CLSID)) {
                    SetRegString(HKEY_CURRENT_USER, L"Software\\Classes\\" + progId + L"\\ShellEx\\" + IPREV, nullptr,
                                 CODE_CLSID);
                }
            }
        }
    } else {
        for (const auto* ce : s_codeExtensions) {
            if (GetCodeExtensionGroup(ce) != group) continue;
            DeleteSubKeyTree(HKEY_CURRENT_USER, L"Software\\Classes\\" + std::wstring(ce) + L"\\ShellEx\\" + IPREV);
            DeleteSubKeyTree(HKEY_CURRENT_USER, L"Software\\Classes\\SystemFileAssociations\\" + std::wstring(ce) +
                                                    L"\\ShellEx\\" + IPREV);
            for (const auto& progId : QueryProgIds(ce)) {
                if (progId.empty() || progId.rfind(L"AppX", 0) == 0) continue;
                std::wstring cur =
                    GetRegString(HKEY_CURRENT_USER, L"Software\\Classes\\" + progId + L"\\ShellEx\\" + IPREV);
                if (EqualIgnoreCase(cur, CODE_CLSID)) {
                    DeleteSubKeyTree(HKEY_CURRENT_USER, L"Software\\Classes\\" + progId + L"\\ShellEx\\" + IPREV);
                }
            }
        }
        if (!IsCodeGroupEnabled(CodeGroup::Programming) && !IsCodeGroupEnabled(CodeGroup::ShellScripts) &&
            !IsCodeGroupEnabled(CodeGroup::ConfigData)) {
            DeleteSubKeyTree(HKEY_CURRENT_USER, L"Software\\Classes\\CLSID\\" + std::wstring(CODE_CLSID));
            HKEY hPh = NULL;
            if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\PreviewHandlers", 0,
                              KEY_SET_VALUE, &hPh) == ERROR_SUCCESS) {
                RegDeleteValueW(hPh, CODE_CLSID);
                RegCloseKey(hPh);
            }
        }
    }
}

// Registers or unregisters HKCU\Software\Classes\<ext>\ShellEx and SystemFileAssociations\<ext>\ShellEx.
// Never writes under UserChoice AppX ProgIDs (e.g. Windows Photos) to avoid hijacking unrelated formats.
void NativeRegistryService::SetFormatEnabled(FormatItemState& fmt, bool enable, bool force,
                                             const std::wstring& cachedDllPath) {
    SetFormatHandlers(fmt, enable && fmt.supportsThumbnail, enable && fmt.supportsPreview, force, cachedDllPath);
}

void NativeRegistryService::SetFormatHandlers(FormatItemState& fmt, bool enableThumb, bool enablePreview, bool force,
                                              const std::wstring& cachedDllPath) {
    const bool wantThumb = enableThumb && fmt.supportsThumbnail && !fmt.thumbnailClsid.empty();
    const bool wantPrev = enablePreview && fmt.supportsPreview && !fmt.previewClsid.empty();
    if (IsRunningPackaged()) {
        if (fmt.supportsThumbnail && !fmt.thumbnailClsid.empty()) {
            SetPackagedHandlerEnabled(L"Thumb_" + fmt.extension, wantThumb);
        }
        if (fmt.supportsPreview && !fmt.previewClsid.empty()) {
            SetPackagedHandlerEnabled(L"Prev_" + fmt.extension, wantPrev);
        }
        fmt.thumbnailEnabled = wantThumb;
        fmt.previewEnabled = wantPrev;
        fmt.isEnabled = (wantThumb || wantPrev);
        return;
    }
    const std::wstring targetDll =
        (wantThumb || wantPrev) ? (cachedDllPath.empty() ? GetTargetDllPath() : cachedDllPath) : L"";

    bool registeredThumb = false;
    if (wantThumb) {
        bool canSetThumbnail = true;
        if (EqualIgnoreCase(fmt.extension, L".blend") && !force) {
            if (HasExternalThumbnailProvider(fmt.extension, fmt.thumbnailClsid)) {
                canSetThumbnail = false;
            }
        }
        if (canSetThumbnail) {
            std::wstring clsidKey = L"Software\\Classes\\CLSID\\" + fmt.thumbnailClsid;
            SetRegString(HKEY_CURRENT_USER, clsidKey, nullptr, fmt.displayName);
            // Never inside Explorer itself; the original ShellThumbs did that for .sbsar.
            DeleteRegValue(clsidKey, L"DisableProcessIsolation");
            SetRegString(HKEY_CURRENT_USER, clsidKey + L"\\InprocServer32", nullptr, targetDll);
            SetRegString(HKEY_CURRENT_USER, clsidKey + L"\\InprocServer32", L"ThreadingModel", L"Both");

            SetRegString(HKEY_CURRENT_USER, L"Software\\Classes\\" + fmt.extension + L"\\ShellEx\\" + ITHUMB, nullptr,
                         fmt.thumbnailClsid);
            SetRegString(HKEY_CURRENT_USER,
                         L"Software\\Classes\\SystemFileAssociations\\" + fmt.extension + L"\\ShellEx\\" + ITHUMB,
                         nullptr, fmt.thumbnailClsid);
            registeredThumb = true;
        }
    } else {
        DeleteSubKeyTree(HKEY_CURRENT_USER, L"Software\\Classes\\" + fmt.extension + L"\\ShellEx\\" + ITHUMB);
        DeleteSubKeyTree(HKEY_CURRENT_USER,
                         L"Software\\Classes\\SystemFileAssociations\\" + fmt.extension + L"\\ShellEx\\" + ITHUMB);
        if (!fmt.thumbnailClsid.empty()) {
            DeleteSubKeyTree(HKEY_CURRENT_USER, L"Software\\Classes\\CLSID\\" + fmt.thumbnailClsid);
        }
    }

    bool registeredPrev = false;
    if (wantPrev) {
        std::wstring prevName = L"ShellThumbs " + fmt.displayName + L" Preview Handler";
        std::wstring clsidKey = L"Software\\Classes\\CLSID\\" + fmt.previewClsid;
        SetRegString(HKEY_CURRENT_USER, clsidKey, nullptr, prevName);
        SetRegString(HKEY_CURRENT_USER, clsidKey, L"DisplayName", prevName);
        UseOwnPreviewHost(clsidKey);
        SetRegString(HKEY_CURRENT_USER, clsidKey + L"\\InprocServer32", nullptr, targetDll);
        SetRegString(HKEY_CURRENT_USER, clsidKey + L"\\InprocServer32", L"ThreadingModel", L"Both");

        SetRegString(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\PreviewHandlers",
                     fmt.previewClsid.c_str(), prevName);

        SetRegString(HKEY_CURRENT_USER, L"Software\\Classes\\" + fmt.extension + L"\\ShellEx\\" + IPREV, nullptr,
                     fmt.previewClsid);
        SetRegString(HKEY_CURRENT_USER,
                     L"Software\\Classes\\SystemFileAssociations\\" + fmt.extension + L"\\ShellEx\\" + IPREV, nullptr,
                     fmt.previewClsid);

        for (const auto& progId : QueryProgIds(fmt.extension)) {
            if (progId.empty() || progId.rfind(L"AppX", 0) == 0 || progId.rfind(L"Applications\\", 0) == 0) continue;
            std::wstring existing = GetRegString(HKEY_CLASSES_ROOT, progId + L"\\ShellEx\\" + IPREV);
            if (!existing.empty() && !EqualIgnoreCase(existing, fmt.previewClsid)) {
                SetRegString(HKEY_CURRENT_USER, L"Software\\Classes\\" + progId + L"\\ShellEx\\" + IPREV, nullptr,
                             fmt.previewClsid);
            }
        }
        registeredPrev = true;
    } else {
        DeleteSubKeyTree(HKEY_CURRENT_USER, L"Software\\Classes\\" + fmt.extension + L"\\ShellEx\\" + IPREV);
        for (const auto& progId : QueryProgIds(fmt.extension)) {
            if (progId.empty() || progId.rfind(L"AppX", 0) == 0 || progId.rfind(L"Applications\\", 0) == 0) continue;
            std::wstring cur =
                GetRegString(HKEY_CURRENT_USER, L"Software\\Classes\\" + progId + L"\\ShellEx\\" + IPREV);
            if (!fmt.previewClsid.empty() && EqualIgnoreCase(cur, fmt.previewClsid)) {
                DeleteSubKeyTree(HKEY_CURRENT_USER, L"Software\\Classes\\" + progId + L"\\ShellEx\\" + IPREV);
            }
        }
        DeleteSubKeyTree(HKEY_CURRENT_USER,
                         L"Software\\Classes\\SystemFileAssociations\\" + fmt.extension + L"\\ShellEx\\" + IPREV);

        if (!fmt.previewClsid.empty()) {
            DeleteSubKeyTree(HKEY_CURRENT_USER, L"Software\\Classes\\CLSID\\" + fmt.previewClsid);
            HKEY hPh = NULL;
            if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\PreviewHandlers", 0,
                              KEY_SET_VALUE, &hPh) == ERROR_SUCCESS) {
                RegDeleteValueW(hPh, fmt.previewClsid.c_str());
                RegCloseKey(hPh);
            }
        }
    }

    fmt.thumbnailEnabled = registeredThumb;
    fmt.previewEnabled = registeredPrev;
    fmt.isEnabled = registeredThumb || registeredPrev;
}

void NativeRegistryService::InstallAllFormats(std::vector<FormatItemState>& formats) {
    const std::wstring targetDll = IsRunningPackaged() ? L"" : GetTargetDllPath();
    for (auto& fmt : formats) {
        SetFormatEnabled(fmt, true, true, targetDll);
    }
    SetCodeFormatsEnabled(true);
    RestartExplorer();
}

void NativeRegistryService::UninstallAllFormats(std::vector<FormatItemState>& formats) {
    for (auto& fmt : formats) {
        SetFormatEnabled(fmt, false, true);
    }
    SetCodeFormatsEnabled(false);
    if (!IsRunningPackaged()) {
        CleanAllOurProgIdShellEx();
        DeleteSubKeyTree(HKEY_CURRENT_USER, L"Software\\Classes\\AppID\\" + std::wstring(APPID));
    }
    RestartExplorer();
}

void NativeRegistryService::NotifyShell() {
    if (SettingsSubkeyStorage() != L"Software\\ShellThumbs\\Settings") return;
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST | SHCNF_FLUSHNOWAIT, NULL, NULL);

    // Terminate prevhost instances
    TerminateProcessesByName(L"prevhost.exe");

    // Refresh CabinetWClass windows
    HWND hwnd = NULL;
    while ((hwnd = FindWindowExW(NULL, hwnd, L"CabinetWClass", NULL)) != NULL) {
        PostMessageW(hwnd, WM_COMMAND, static_cast<WPARAM>(CMD_EXPLORER_REFRESH), 0);
    }
}

void NativeRegistryService::NotifySettingsChanged(bool notifyShell) {
    if (SettingsSubkeyStorage() != L"Software\\ShellThumbs\\Settings") return;
    // Notify all active ShellThumbs preview host windows in real-time
    // without killing prevhost.exe or disturbing File Explorer windows
    EnumWindows(
        [](HWND top, LPARAM) -> BOOL {
            EnumChildWindows(
                top,
                [](HWND child, LPARAM) -> BOOL {
                    wchar_t cls[64] = {0};
                    if (GetClassNameW(child, cls, 64) && wcsncmp(cls, L"ShellThumbs", 11) == 0) {
                        PostMessageW(child, WM_SETTINGCHANGE, 0, 0);
                    }
                    return TRUE;
                },
                0);
            return TRUE;
        },
        0);

    DWORD_PTR res = 0;
    SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0, reinterpret_cast<LPARAM>(L"ShellThumbsSettings"),
                        SMTO_ABORTIFHUNG, 50, &res);

    if (notifyShell) {
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, NULL, NULL);
    }
}

namespace {
// Gracefully shuts down explorer.exe & prevhost.exe, optionally purges thumbnail/icon caches, and relaunches Explorer.
CachePurgeResult StopExplorerPurgeAndRestart(bool purgeCaches) {
    CachePurgeResult result;
    std::vector<HANDLE> explorerProcs;
    std::vector<HANDLE> prevhostProcs;

    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W pe{};
        pe.dwSize = sizeof(pe);
        if (Process32FirstW(snap, &pe)) {
            do {
                if (_wcsicmp(pe.szExeFile, L"explorer.exe") == 0) {
                    HANDLE hProc = OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE, FALSE, pe.th32ProcessID);
                    if (hProc) explorerProcs.push_back(hProc);
                } else if (_wcsicmp(pe.szExeFile, L"prevhost.exe") == 0) {
                    HANDLE hProc = OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE, FALSE, pe.th32ProcessID);
                    if (hProc) prevhostProcs.push_back(hProc);
                }
            } while (Process32NextW(snap, &pe));
        }
        CloseHandle(snap);
    }

    // Request a graceful shell exit first (avoids 0xc0000142 / session teardown races).
    if (HWND hTray = FindWindowW(L"Shell_TrayWnd", nullptr)) {
        PostMessageW(hTray, 0x5B4, 0, 0);
    }
    for (HANDLE h : explorerProcs) {
        if (WaitForSingleObject(h, 3000) == WAIT_TIMEOUT) {
            TerminateProcess(h, 1);
            WaitForSingleObject(h, 2000);
        }
        CloseHandle(h);
    }
    for (HANDLE h : prevhostProcs) {
        TerminateProcess(h, 0);
        WaitForSingleObject(h, 1500);
        CloseHandle(h);
    }

    Sleep(400);

    if (purgeCaches) {
        wchar_t localApp[MAX_PATH]{};
        if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA, NULL, 0, localApp))) {
            std::filesystem::path expCache = std::filesystem::path(localApp) / L"Microsoft\\Windows\\Explorer";
            std::error_code ec;
            if (std::filesystem::exists(expCache, ec)) {
                for (const auto& entry : std::filesystem::directory_iterator(expCache, ec)) {
                    std::wstring fn = entry.path().filename().wstring();
                    if (fn.rfind(L"thumbcache_", 0) == 0 || fn.rfind(L"iconcache_", 0) == 0) {
                        std::error_code rmEc;
                        if (std::filesystem::remove(entry.path(), rmEc)) {
                            ++result.deletedFiles;
                        } else {
                            ++result.lockedFiles;
                        }
                    }
                }
            }
        }
    }

    // Check if Windows AutoRestartShell already relaunched explorer.exe.
    Sleep(500);
    bool explorerRunning = false;
    HANDLE snapCheck = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapCheck != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W pe{};
        pe.dwSize = sizeof(pe);
        if (Process32FirstW(snapCheck, &pe)) {
            do {
                if (_wcsicmp(pe.szExeFile, L"explorer.exe") == 0) {
                    explorerRunning = true;
                    break;
                }
            } while (Process32NextW(snapCheck, &pe));
        }
        CloseHandle(snapCheck);
    }

    if (!explorerRunning) {
        wchar_t winDir[MAX_PATH]{};
        if (GetWindowsDirectoryW(winDir, MAX_PATH)) {
            std::wstring expPath = std::wstring(winDir) + L"\\explorer.exe";
            STARTUPINFOW si{};
            si.cb = sizeof(si);
            PROCESS_INFORMATION pi{};
            if (CreateProcessW(expPath.c_str(), nullptr, nullptr, nullptr, FALSE,
                               DETACHED_PROCESS | CREATE_NEW_PROCESS_GROUP | CREATE_BREAKAWAY_FROM_JOB, nullptr, winDir,
                               &si, &pi) ||
                CreateProcessW(expPath.c_str(), nullptr, nullptr, nullptr, FALSE,
                               DETACHED_PROCESS | CREATE_NEW_PROCESS_GROUP, nullptr, winDir, &si, &pi)) {
                CloseHandle(pi.hThread);
                CloseHandle(pi.hProcess);
            }
        }
    }

    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST | SHCNF_FLUSHNOWAIT, NULL, NULL);
    SHChangeNotify(SHCNE_UPDATEIMAGE, SHCNF_DWORD | SHCNF_FLUSHNOWAIT, NULL, NULL);

    HWND hwnd = NULL;
    while ((hwnd = FindWindowExW(NULL, hwnd, L"CabinetWClass", NULL)) != NULL) {
        PostMessageW(hwnd, WM_COMMAND, static_cast<WPARAM>(CMD_EXPLORER_REFRESH), 0);
    }
    return result;
}
} // namespace

// Gracefully stops and relaunches explorer.exe cleanly while clearing thumbcache_*.db.
void NativeRegistryService::RestartExplorer() {
    (void)StopExplorerPurgeAndRestart(true);
}

int NativeRegistryService::GetSettingInt(const std::wstring& name, int defaultValue) {
    HKEY hKey = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, SettingsSubkeyStorage().c_str(), 0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        DWORD val = 0, size = sizeof(DWORD), type = REG_DWORD;
        if (RegQueryValueExW(hKey, name.c_str(), NULL, &type, reinterpret_cast<LPBYTE>(&val), &size) == ERROR_SUCCESS) {
            RegCloseKey(hKey);
            return static_cast<int>(val);
        }
        RegCloseKey(hKey);
    }
    return defaultValue;
}

void NativeRegistryService::SetSettingInt(const std::wstring& name, int value) {
    HKEY hKey = NULL;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, SettingsSubkeyStorage().c_str(), 0, NULL, REG_OPTION_NON_VOLATILE, KEY_WRITE,
                        NULL, &hKey, NULL) == ERROR_SUCCESS) {
        DWORD val = static_cast<DWORD>(value);
        RegSetValueExW(hKey, name.c_str(), 0, REG_DWORD, reinterpret_cast<const BYTE*>(&val), sizeof(DWORD));
        RegCloseKey(hKey);
    }
}

std::wstring NativeRegistryService::GetSettingString(const std::wstring& name, const std::wstring& defaultValue) {
    HKEY hKey = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, SettingsSubkeyStorage().c_str(), 0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        DWORD type = 0;
        DWORD size = 0;
        if (RegQueryValueExW(hKey, name.c_str(), NULL, &type, nullptr, &size) == ERROR_SUCCESS &&
            (type == REG_SZ || type == REG_EXPAND_SZ) && size >= sizeof(wchar_t)) {
            std::wstring buf(size / sizeof(wchar_t), L'\0');
            if (RegQueryValueExW(hKey, name.c_str(), NULL, &type, reinterpret_cast<LPBYTE>(buf.data()), &size) ==
                ERROR_SUCCESS) {
                while (!buf.empty() && buf.back() == L'\0')
                    buf.pop_back();
                RegCloseKey(hKey);
                return buf;
            }
        }
        RegCloseKey(hKey);
    }
    return defaultValue;
}

void NativeRegistryService::SetSettingString(const std::wstring& name, const std::wstring& value) {
    HKEY hKey = NULL;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, SettingsSubkeyStorage().c_str(), 0, NULL, REG_OPTION_NON_VOLATILE, KEY_WRITE,
                        NULL, &hKey, NULL) == ERROR_SUCCESS) {
        DWORD bytes = static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t));
        RegSetValueExW(hKey, name.c_str(), 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()), bytes);
        RegCloseKey(hKey);
    }
}

// Scans all registered formats for third-party ShellEx overrides that shadow ShellThumbs.
std::vector<FormatConflict> NativeRegistryService::DetectConflicts(const std::vector<FormatItemState>& formats) {
    if (IsRunningPackaged()) {
        return {};
    }
    std::vector<FormatConflict> conflicts;

    auto resolveClsidLabel = [](const std::wstring& clsid) -> std::wstring {
        std::wstring label = GetRegString(HKEY_CLASSES_ROOT, L"CLSID\\" + clsid);
        if (label.empty()) {
            std::wstring inproc = GetRegString(HKEY_CLASSES_ROOT, L"CLSID\\" + clsid + L"\\InprocServer32");
            if (!inproc.empty()) {
                size_t slash = inproc.find_last_of(L"\\/");
                label = (slash != std::wstring::npos) ? inproc.substr(slash + 1) : inproc;
            }
        }
        return label.empty() ? clsid : label;
    };

    for (const auto& fmt : formats) {
        if (!fmt.isEnabled) continue;

        auto checkSide = [&](const wchar_t* shellExGuid, const std::wstring& ourClsid, const wchar_t* sideLabel) {
            if (ourClsid.empty()) return;
            std::wstring foundClsid;
            std::wstring foundSource;

            auto checkKey = [&](HKEY root, const std::wstring& subkey, const std::wstring& label) {
                if (!foundClsid.empty()) return;
                std::wstring val = GetRegString(root, subkey);
                if (!val.empty() && !EqualIgnoreCase(val, ourClsid) && !IsOurClsid(val)) {
                    foundClsid = val;
                    foundSource = label;
                }
            };

            // Check UserChoice / ProgID overrides (highest Explorer priority)
            for (const auto& progId : QueryProgIds(fmt.extension)) {
                checkKey(HKEY_CURRENT_USER, L"Software\\Classes\\" + progId + L"\\ShellEx\\" + shellExGuid,
                         std::wstring(sideLabel) + L", User default app");
                checkKey(HKEY_CLASSES_ROOT, progId + L"\\ShellEx\\" + shellExGuid,
                         std::wstring(sideLabel) + L", Windows default app");
            }
            // Check extension-level HKCU / HKCR overrides
            checkKey(HKEY_CURRENT_USER, L"Software\\Classes\\" + fmt.extension + L"\\ShellEx\\" + shellExGuid,
                     std::wstring(sideLabel) + L", User setting");
            checkKey(HKEY_CLASSES_ROOT, fmt.extension + L"\\ShellEx\\" + shellExGuid,
                     std::wstring(sideLabel) + L", System setting");

            if (!foundClsid.empty()) {
                conflicts.push_back(
                    FormatConflict{fmt.extension, foundClsid, resolveClsidLabel(foundClsid), foundSource});
            }
        };

        if (fmt.supportsThumbnail && fmt.thumbnailEnabled) {
            checkSide(ITHUMB, fmt.thumbnailClsid, L"Thumbnail");
        }
        if (fmt.supportsPreview && fmt.previewEnabled) {
            checkSide(IPREV, fmt.previewClsid, L"Preview");
        }
    }
    return conflicts;
}

int NativeRegistryService::ResolveConflicts(std::vector<FormatItemState>& formats) {
    auto conflicts = DetectConflicts(formats);
    if (conflicts.empty()) return 0;

    const std::wstring targetDll = GetTargetDllPath();
    int resolved = 0;
    for (const auto& c : conflicts) {
        for (auto& fmt : formats) {
            if (EqualIgnoreCase(fmt.extension, c.extension)) {
                SetFormatHandlers(fmt, fmt.thumbnailEnabled, fmt.previewEnabled, true, targetDll);
                ++resolved;
                break;
            }
        }
    }
    if (IsCodeFormatsEnabled()) {
        SetCodeFormatsEnabled(true);
    }
    NotifyShell();
    return resolved;
}

// Gracefully stops Explorer to unlock and delete thumbcache_*.db / iconcache_*.db files, then restarts Explorer.
CachePurgeResult NativeRegistryService::PurgeThumbnailCache() {
    return StopExplorerPurgeAndRestart(true);
}

bool NativeRegistryService::ExportSettingsToFile(const std::wstring& filePath) {
    if (filePath.empty()) return false;
    using namespace winrt::Windows::Data::Json;

    JsonObject root;
    JsonObject settingsObj;
    JsonObject stringsObj;

    HKEY hKey = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, SettingsSubkeyStorage().c_str(), 0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        wchar_t valName[256];
        DWORD idx = 0;
        std::vector<BYTE> dataBuf(4096);
        while (true) {
            DWORD nameLen = 256;
            DWORD type = 0;
            DWORD dataSize = static_cast<DWORD>(dataBuf.size());
            LSTATUS st = RegEnumValueW(hKey, idx, valName, &nameLen, NULL, &type, dataBuf.data(), &dataSize);
            if (st == ERROR_MORE_DATA && dataSize > dataBuf.size() && dataSize <= 1024 * 1024) {
                dataBuf.resize(dataSize);
                nameLen = 256;
                st = RegEnumValueW(hKey, idx, valName, &nameLen, NULL, &type, dataBuf.data(), &dataSize);
            }
            ++idx;
            if (st == ERROR_NO_MORE_ITEMS) break;
            if (st != ERROR_SUCCESS) continue;
            std::wstring keyW(valName, nameLen);
            if (type == REG_DWORD && dataSize >= sizeof(DWORD)) {
                DWORD dw = 0;
                memcpy(&dw, dataBuf.data(), sizeof(DWORD));
                settingsObj.Insert(winrt::hstring(keyW), JsonValue::CreateNumberValue(static_cast<int>(dw)));
            } else if ((type == REG_SZ || type == REG_EXPAND_SZ) && dataSize >= sizeof(wchar_t)) {
                std::wstring valW(reinterpret_cast<const wchar_t*>(dataBuf.data()), dataSize / sizeof(wchar_t));
                while (!valW.empty() && valW.back() == L'\0')
                    valW.pop_back();
                stringsObj.Insert(winrt::hstring(keyW), JsonValue::CreateStringValue(winrt::hstring(valW)));
            }
        }
        RegCloseKey(hKey);
    }

    root.Insert(L"version", JsonValue::CreateNumberValue(2));
    root.Insert(L"settings", settingsObj);
    root.Insert(L"strings", stringsObj);
    root.Insert(L"codeFormatsEnabled", JsonValue::CreateBooleanValue(IsCodeFormatsEnabled()));

    JsonObject formatsObj;
    auto guidToStr = [](const GUID& g) -> std::wstring {
        wchar_t buf[40]{};
        StringFromGUID2(g, buf, ARRAYSIZE(buf));
        return std::wstring(buf);
    };
    for (const auto& d : FormatRegistry::GetAllFormats()) {
        FormatItemState st{};
        st.extension = d.extension;
        st.displayName = d.displayName;
        st.supportsThumbnail = (d.clsidThumbnail != CLSID_NULL);
        st.supportsPreview = (d.clsidPreview != CLSID_NULL);
        st.thumbnailClsid = st.supportsThumbnail ? guidToStr(d.clsidThumbnail) : L"";
        st.previewClsid = st.supportsPreview ? guidToStr(d.clsidPreview) : L"";
        RefreshFormatState(st);

        const wchar_t* modeStr = L"off";
        if (st.thumbnailEnabled && st.previewEnabled) {
            modeStr = L"both";
        } else if (st.thumbnailEnabled) {
            modeStr = L"thumb";
        } else if (st.previewEnabled) {
            modeStr = L"preview";
        }
        formatsObj.Insert(winrt::hstring(st.extension), JsonValue::CreateStringValue(modeStr));
    }
    root.Insert(L"formats", formatsObj);

    winrt::hstring jsonH = root.Stringify();
    std::wstring jsonW(jsonH);
    int u8len =
        WideCharToMultiByte(CP_UTF8, 0, jsonW.c_str(), static_cast<int>(jsonW.size()), nullptr, 0, nullptr, nullptr);
    std::string utf8(static_cast<size_t>(u8len), '\0');
    if (u8len > 0) {
        WideCharToMultiByte(CP_UTF8, 0, jsonW.c_str(), static_cast<int>(jsonW.size()), utf8.data(), u8len, nullptr,
                            nullptr);
    }

    std::ofstream out{std::filesystem::path(filePath), std::ios::binary};
    if (!out.is_open()) return false;
    out.write(utf8.data(), static_cast<std::streamsize>(utf8.size()));
    return out.good();
}

bool NativeRegistryService::ImportSettingsFromFile(const std::wstring& filePath) {
    if (filePath.empty()) return false;
    std::error_code ec;
    auto fsize = std::filesystem::file_size(std::filesystem::path(filePath), ec);
    if (ec || fsize == 0 || fsize > 4ULL * 1024ULL * 1024ULL) return false;
    std::ifstream in{std::filesystem::path(filePath), std::ios::binary};
    if (!in.is_open()) return false;
    std::stringstream ss;
    ss << in.rdbuf();
    std::string content = ss.str();

    int wlen = MultiByteToWideChar(CP_UTF8, 0, content.c_str(), static_cast<int>(content.size()), nullptr, 0);
    if (wlen <= 0) return false;
    std::wstring wcontent(static_cast<size_t>(wlen), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, content.c_str(), static_cast<int>(content.size()), wcontent.data(), wlen);

    using namespace winrt::Windows::Data::Json;
    JsonObject root{nullptr};
    if (!JsonObject::TryParse(winrt::hstring(wcontent), root)) return false;

    int imported = 0;
    if (root.HasKey(L"settings") && root.Lookup(L"settings").ValueType() == JsonValueType::Object) {
        JsonObject settingsObj = root.GetNamedObject(L"settings");
        for (const auto& kv : settingsObj) {
            if (kv.Value().ValueType() == JsonValueType::Number) {
                SetSettingInt(std::wstring(kv.Key()), static_cast<int>(kv.Value().GetNumber()));
                ++imported;
            }
        }
        if (root.HasKey(L"strings") && root.Lookup(L"strings").ValueType() == JsonValueType::Object) {
            JsonObject stringsObj = root.GetNamedObject(L"strings");
            for (const auto& kv : stringsObj) {
                if (kv.Value().ValueType() == JsonValueType::String) {
                    SetSettingString(std::wstring(kv.Key()), std::wstring(kv.Value().GetString()));
                    ++imported;
                }
            }
        }
        if (!(SettingsSubkeyStorage() != L"Software\\ShellThumbs\\Settings")) {
            if (root.HasKey(L"codeFormatsEnabled") &&
                root.Lookup(L"codeFormatsEnabled").ValueType() == JsonValueType::Boolean) {
                SetCodeFormatsEnabled(root.GetNamedBoolean(L"codeFormatsEnabled"));
                ++imported;
            }
            if (root.HasKey(L"formats") && root.Lookup(L"formats").ValueType() == JsonValueType::Object) {
                JsonObject formatsObj = root.GetNamedObject(L"formats");
                const std::wstring targetDll = GetTargetDllPath();
                auto guidToStr = [](const GUID& g) -> std::wstring {
                    wchar_t buf[40]{};
                    StringFromGUID2(g, buf, ARRAYSIZE(buf));
                    return std::wstring(buf);
                };
                for (const auto& d : FormatRegistry::GetAllFormats()) {
                    winrt::hstring extKey(d.extension);
                    if (!formatsObj.HasKey(extKey)) continue;
                    IJsonValue val = formatsObj.Lookup(extKey);
                    if (val.ValueType() != JsonValueType::String) continue;
                    std::wstring mode(val.GetString());
                    FormatItemState st{};
                    st.extension = d.extension;
                    st.displayName = d.displayName;
                    st.supportsThumbnail = (d.clsidThumbnail != CLSID_NULL);
                    st.supportsPreview = (d.clsidPreview != CLSID_NULL);
                    st.thumbnailClsid = st.supportsThumbnail ? guidToStr(d.clsidThumbnail) : L"";
                    st.previewClsid = st.supportsPreview ? guidToStr(d.clsidPreview) : L"";
                    bool wantThumb = (mode == L"both" || mode == L"thumb");
                    bool wantPrev = (mode == L"both" || mode == L"preview");
                    SetFormatHandlers(st, wantThumb, wantPrev, true, targetDll);
                    ++imported;
                }
            }
        }
    } else {
        // Legacy flat JSON: { "AppTheme": 2, ... }
        for (const auto& kv : root) {
            if (kv.Value().ValueType() == JsonValueType::Number) {
                SetSettingInt(std::wstring(kv.Key()), static_cast<int>(kv.Value().GetNumber()));
                ++imported;
            }
        }
    }

    if (imported > 0) {
        NotifySettingsChanged(true);
    }
    return imported > 0;
}

void NativeRegistryService::ResetAllSettings() {
    DeleteSubKeyTree(HKEY_CURRENT_USER, SettingsSubkeyStorage().c_str());
    NotifySettingsChanged(true);
}

void NativeRegistryService::SetSettingsSubkeyForTest(const wchar_t* subkey) {
    SettingsSubkeyStorage() = (subkey && *subkey) ? subkey : L"Software\\ShellThumbs\\Settings";
}

} // namespace ShellThumbs
