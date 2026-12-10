// SPDX-License-Identifier: MIT
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include "UpdateChecker.hpp"
#include "Utf8.hpp"

#include <algorithm>
#include <atomic>
#include <bcrypt.h>
#include <cctype>
#include <cstdio>
#include <format>
#include <fstream>
#include <shlobj.h>
#include <shellapi.h>
#include <thread>
#ifdef SHELLTHUMBS_ENABLE_UPDATE_CHECK
#include <winhttp.h>
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>
#endif

namespace ShellThumbs::App {

std::string GetAppVersion() {
    // Cache once from the executable's VS_FIXEDFILEINFO version resource (falls back to "1.0.0").
    static const std::string cached = []() -> std::string {
        wchar_t modPath[MAX_PATH] = {};
        if (GetModuleFileNameW(nullptr, modPath, MAX_PATH) > 0) {
            DWORD dummy = 0;
            DWORD infoSize = GetFileVersionInfoSizeW(modPath, &dummy);
            if (infoSize > 0) {
                std::vector<BYTE> buf(infoSize);
                if (GetFileVersionInfoW(modPath, 0, infoSize, buf.data())) {
                    VS_FIXEDFILEINFO* ffi = nullptr;
                    UINT len = 0;
                    if (VerQueryValueW(buf.data(), L"\\", reinterpret_cast<LPVOID*>(&ffi), &len) && ffi &&
                        len >= sizeof(VS_FIXEDFILEINFO)) {
                        uint16_t maj = HIWORD(ffi->dwFileVersionMS);
                        uint16_t min = LOWORD(ffi->dwFileVersionMS);
                        uint16_t bld = HIWORD(ffi->dwFileVersionLS);
                        uint16_t rev = LOWORD(ffi->dwFileVersionLS);
                        if (rev == 0) return std::format("{}.{}.{}", maj, min, bld);
                        return std::format("{}.{}.{}.{}", maj, min, bld, rev);
                    }
                }
            }
        }
        return "1.0.0";
    }();
    return cached;
}

#ifdef SHELLTHUMBS_ENABLE_UPDATE_CHECK
namespace {

// RAII wrapper for WinHTTP HINTERNET handles so early returns never leak handles.
struct ScopedHInternet {
    HINTERNET handle = nullptr;
    explicit ScopedHInternet(HINTERNET h = nullptr) : handle(h) {}
    ~ScopedHInternet() {
        if (handle) WinHttpCloseHandle(handle);
    }
    ScopedHInternet(const ScopedHInternet&) = delete;
    ScopedHInternet& operator=(const ScopedHInternet&) = delete;
    operator HINTERNET() const { return handle; }
    explicit operator bool() const { return handle != nullptr; }
};

struct ScopedBCryptHash {
    BCRYPT_HASH_HANDLE handle = nullptr;
    ~ScopedBCryptHash() {
        if (handle) BCryptDestroyHash(handle);
    }
};

std::string NormalizeHexLower(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        if (std::isxdigit(c)) {
            out.push_back(static_cast<char>(std::tolower(c)));
        }
    }
    return out;
}

std::string SanitizeVersionFilename(std::string_view ver) {
    std::string out;
    for (unsigned char c : ver) {
        if (std::isalnum(c) || c == '.' || c == '-' || c == '_') {
            out.push_back(static_cast<char>(c));
        }
    }
    if (out.empty()) out = "latest";
    return out;
}

// Performs an HTTPS GET request for small text/JSON payloads (up to maxBytes).
bool HttpGetSmallText(const std::wstring& fullUrl, const wchar_t* extraHeaders, std::size_t maxBytes,
                      DWORD& outStatusCode, std::string& outBody) {
    outStatusCode = 0;
    outBody.clear();

    URL_COMPONENTSW uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256]{};
    wchar_t path[2048]{};
    uc.lpszHostName = host;
    uc.dwHostNameLength = ARRAYSIZE(host);
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = ARRAYSIZE(path);
    if (!WinHttpCrackUrl(fullUrl.c_str(), static_cast<DWORD>(fullUrl.size()), 0, &uc) ||
        uc.nScheme != INTERNET_SCHEME_HTTPS) {
        return false;
    }

    const std::wstring wUa = WideFromUtf8("ShellThumbs/" + GetAppVersion());
    ScopedHInternet hSession(
        WinHttpOpen(wUa.c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    if (!hSession) return false;

    WinHttpSetTimeouts(hSession, 5000, 5000, 5000, 15000);
    ScopedHInternet hConnect(WinHttpConnect(hSession, host, uc.nPort, 0));
    if (!hConnect) return false;

    ScopedHInternet hRequest(WinHttpOpenRequest(hConnect, L"GET", path, nullptr, WINHTTP_NO_REFERER,
                                                WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE));
    if (!hRequest) return false;

    DWORD redirectPolicy = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
    WinHttpSetOption(hRequest, WINHTTP_OPTION_REDIRECT_POLICY, &redirectPolicy, sizeof(redirectPolicy));

    const DWORD hdrLen = extraHeaders ? static_cast<DWORD>(-1) : 0;
    if (!WinHttpSendRequest(hRequest, extraHeaders, hdrLen, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(hRequest, nullptr)) {
        return false;
    }

    DWORD statusSize = sizeof(outStatusCode);
    WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                        &outStatusCode, &statusSize, WINHTTP_NO_HEADER_INDEX);
    if (outStatusCode != 200) return false;

    DWORD avail = 0;
    while (WinHttpQueryDataAvailable(hRequest, &avail) && avail > 0 && outBody.size() < maxBytes) {
        DWORD toRead = static_cast<DWORD>(std::min<std::size_t>(avail, maxBytes - outBody.size()));
        std::string chunk(toRead, '\0');
        DWORD read = 0;
        if (WinHttpReadData(hRequest, chunk.data(), toRead, &read) && read > 0) {
            chunk.resize(read);
            outBody += chunk;
        } else {
            break;
        }
    }
    return true;
}

// Extracts the 64-char SHA-256 hex digest for `targetFileLower` (e.g. "shellthumbssetup.exe" or "shellthumbs.exe") from
// SHA256SUMS.txt.
std::string ParseSha256SumsForFile(const std::string& sumsText, std::string_view targetFileLower) {
    std::size_t pos = 0;
    while (pos < sumsText.size()) {
        std::size_t eol = sumsText.find('\n', pos);
        if (eol == std::string::npos) eol = sumsText.size();
        std::string line = sumsText.substr(pos, eol - pos);
        pos = (eol < sumsText.size()) ? (eol + 1) : eol;

        std::string lowerLine = StringToLower(line);
        if (lowerLine.find(targetFileLower) != std::string::npos) {
            std::string hex;
            for (unsigned char c : line) {
                if (std::isxdigit(c)) {
                    hex.push_back(static_cast<char>(std::tolower(c)));
                    if (hex.size() == 64) return hex;
                } else {
                    break;
                }
            }
        }
    }
    return {};
}

} // namespace

bool IsSafeGitHubReleaseUrl(std::string_view url) {
    return url.rfind("https://github.com/jishnu-kv/ShellThumbs/", 0) == 0;
}

bool IsSafeGitHubDownloadUrl(std::string_view url) {
    return url.rfind("https://github.com/jishnu-kv/ShellThumbs/releases/download/", 0) == 0 ||
           url.rfind("https://objects.githubusercontent.com/", 0) == 0 ||
           url.rfind("https://release-assets.githubusercontent.com/", 0) == 0;
}

std::vector<int> ParseVersionParts(const std::string& ver, bool* outIsPreRelease) {
    std::vector<int> parts;
    std::string s = ver;

    // Strip optional leading 'v'/'V' prefix (e.g. "v1.2.3" -> "1.2.3").
    if (!s.empty() && (s[0] == 'v' || s[0] == 'V')) s.erase(0, 1);

    // Strip pre-release suffix (e.g. "-beta.1") and record whether this is a pre-release.
    const std::size_t dash = s.find('-');
    if (outIsPreRelease) *outIsPreRelease = (dash != std::string::npos);
    if (dash != std::string::npos) s.resize(dash);

    // Parse up to 4 dot-separated numeric segments, capping each at 999999 to prevent overflow.
    std::size_t start = 0;
    while (start < s.size() && parts.size() < 4) {
        std::size_t dot = s.find('.', start);
        std::string token = (dot == std::string::npos) ? s.substr(start) : s.substr(start, dot - start);
        long long val = 0;
        for (char c : token) {
            if (c >= '0' && c <= '9') {
                val = std::min(val * 10 + (c - '0'), 999999LL);
            } else {
                break;
            }
        }
        parts.push_back(static_cast<int>(val));
        if (dot == std::string::npos) break;
        start = dot + 1;
    }

    // Pad missing minor/build/revision segments with 0 for uniform 4-part comparison.
    while (parts.size() < 4)
        parts.push_back(0);
    return parts;
}

bool IsNewerVersion(const std::string& latest, const std::string& current) {
    bool latestPre = false;
    bool currentPre = false;
    auto a = ParseVersionParts(latest, &latestPre);
    auto b = ParseVersionParts(current, &currentPre);
    for (std::size_t i = 0; i < 4; ++i) {
        if (a[i] != b[i]) return a[i] > b[i];
    }
    // If numeric parts are equal, a stable release is newer than a pre-release.
    return currentPre && !latestPre;
}

std::filesystem::path GetPendingUpdatesDir() {
    wchar_t localApp[MAX_PATH]{};
    std::filesystem::path base;
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, localApp))) {
        base = std::filesystem::path(localApp) / L"ShellThumbs" / L"Updates";
    } else {
        std::error_code ec;
        base = std::filesystem::temp_directory_path(ec) / L"ShellThumbs" / L"Updates";
    }
    std::error_code ec;
    std::filesystem::create_directories(base, ec);
    return base;
}

void CleanupPendingUpdates() {
    std::error_code ec;
    const auto dir = GetPendingUpdatesDir();
    if (std::filesystem::exists(dir, ec)) {
        for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
            if (ec) break;
            if (entry.is_regular_file(ec)) {
                std::filesystem::remove(entry.path(), ec);
            }
        }
    }
    const auto tempDir = std::filesystem::temp_directory_path(ec);
    const std::wstring ownName = L"ShellThumbs.Update." + std::to_wstring(GetCurrentProcessId()) + L".exe";
    for (const auto& entry : std::filesystem::directory_iterator(tempDir, ec)) {
        if (ec) break;
        if (!entry.is_regular_file(ec)) continue;
        const std::wstring fn = entry.path().filename().wstring();
        if (fn.starts_with(L"ShellThumbs.Update.") && fn.ends_with(L".exe") && fn != ownName) {
            std::filesystem::remove(entry.path(), ec);
        }
    }
}

void CheckGitHubUpdateDetailedAsync(std::function<void(GitHubUpdateInfo)> callback) {
    static std::atomic<bool> s_inFlight{false};
    if (s_inFlight.exchange(true)) {
        return;
    }
    std::thread([callback = std::move(callback)]() {
        struct InFlightReset {
            std::atomic<bool>& flag;
            ~InFlightReset() { flag.store(false); }
        } reset{s_inFlight};

        GitHubUpdateInfo info{};
        info.releaseUrl = "https://github.com/jishnu-kv/ShellThumbs/releases/latest";

        try {
            std::string body;
            if (HttpGetSmallText(L"https://api.github.com/repos/jishnu-kv/ShellThumbs/releases/latest",
                                 L"Accept: application/vnd.github+json\r\n", 512 * 1024, info.httpStatus, body)) {
                winrt::Windows::Data::Json::JsonObject jsonObj;
                if (winrt::Windows::Data::Json::JsonObject::TryParse(winrt::to_hstring(body), jsonObj)) {
                    info.latestVersion = winrt::to_string(jsonObj.GetNamedString(L"tag_name", L""));
                    std::string url = winrt::to_string(jsonObj.GetNamedString(L"html_url", L""));
                    if (IsSafeGitHubReleaseUrl(url)) info.releaseUrl = std::move(url);

                    std::string sumsUrl;
                    std::string setupUrl, setupDigest;
                    std::uint64_t setupSize = 0;
                    std::string exeUrl, exeDigest;
                    std::uint64_t exeSize = 0;
                    if (jsonObj.HasKey(L"assets")) {
                        auto assets = jsonObj.GetNamedArray(L"assets");
                        for (uint32_t i = 0; i < assets.Size(); ++i) {
                            auto asset = assets.GetObjectAt(i);
                            std::string nameLower = StringToLower(winrt::to_string(asset.GetNamedString(L"name", L"")));
                            std::string dlUrl = winrt::to_string(asset.GetNamedString(L"browser_download_url", L""));
                            std::string digest = winrt::to_string(asset.GetNamedString(L"digest", L""));
                            std::string normDigest =
                                (digest.rfind("sha256:", 0) == 0) ? NormalizeHexLower(digest.substr(7)) : "";
                            std::uint64_t sz = static_cast<std::uint64_t>(asset.GetNamedNumber(L"size", 0.0));
                            if (nameLower == "shellthumbssetup.exe" && IsSafeGitHubDownloadUrl(dlUrl)) {
                                setupUrl = std::move(dlUrl);
                                setupSize = sz;
                                setupDigest = std::move(normDigest);
                            } else if (nameLower == "shellthumbs.exe" && IsSafeGitHubDownloadUrl(dlUrl)) {
                                exeUrl = std::move(dlUrl);
                                exeSize = sz;
                                exeDigest = std::move(normDigest);
                            } else if (nameLower == "sha256sums.txt" && IsSafeGitHubDownloadUrl(dlUrl)) {
                                sumsUrl = std::move(dlUrl);
                            }
                        }
                    }

                    const bool useSetup = !setupUrl.empty();
                    info.downloadUrl = useSetup ? std::move(setupUrl) : std::move(exeUrl);
                    info.assetSize = useSetup ? setupSize : exeSize;
                    info.expectedSha256 = useSetup ? std::move(setupDigest) : std::move(exeDigest);

                    if (!info.latestVersion.empty()) {
                        info.success = true;
                        info.updateAvailable = IsNewerVersion(info.latestVersion, GetAppVersion());
                        if (info.updateAvailable && info.expectedSha256.size() != 64 && !sumsUrl.empty()) {
                            DWORD sumsStatus = 0;
                            std::string sumsBody;
                            if (HttpGetSmallText(WideFromUtf8(sumsUrl), nullptr, 64 * 1024, sumsStatus, sumsBody)) {
                                info.expectedSha256 = ParseSha256SumsForFile(sumsBody, useSetup ? "shellthumbssetup.exe"
                                                                                                : "shellthumbs.exe");
                            }
                        }
                    }
                }
            }
        } catch (...) {
            info.success = false;
        }

        if (callback) {
            callback(std::move(info));
        }
    }).detach();
}

void CheckGitHubUpdateAsync(std::function<void(bool success, bool updateAvailable, std::string latestVersion,
                                               std::string releaseUrl, DWORD httpStatus)>
                                callback) {
    CheckGitHubUpdateDetailedAsync([callback = std::move(callback)](GitHubUpdateInfo info) {
        if (callback) {
            callback(info.success, info.updateAvailable, std::move(info.latestVersion), std::move(info.releaseUrl),
                     info.httpStatus);
        }
    });
}

void FetchGitHubReleaseNotesAsync(
    int count, std::function<void(bool success, std::vector<GitHubReleaseNote> notes, DWORD httpStatus)> callback) {
    static std::atomic<bool> s_notesInFlight{false};
    if (s_notesInFlight.exchange(true)) {
        return;
    }
    const int clampedCount = std::clamp(count, 1, 10);
    std::thread([clampedCount, callback = std::move(callback)]() {
        struct NotesReset {
            std::atomic<bool>& flag;
            ~NotesReset() { flag.store(false); }
        } reset{s_notesInFlight};

        bool ok = false;
        DWORD statusCode = 0;
        std::vector<GitHubReleaseNote> notes;

        try {
            const std::wstring url =
                std::format(L"https://api.github.com/repos/jishnu-kv/ShellThumbs/releases?per_page={}", clampedCount);
            std::string body;
            if (HttpGetSmallText(url, L"Accept: application/vnd.github+json\r\n", 1024 * 1024, statusCode, body)) {
                winrt::Windows::Data::Json::JsonArray arr;
                if (winrt::Windows::Data::Json::JsonArray::TryParse(winrt::to_hstring(body), arr)) {
                    for (uint32_t i = 0; i < arr.Size(); ++i) {
                        auto obj = arr.GetObjectAt(i);
                        GitHubReleaseNote note;
                        note.version = winrt::to_string(obj.GetNamedString(L"tag_name", L""));
                        std::string pub = winrt::to_string(obj.GetNamedString(L"published_at", L""));
                        note.publishedDate = (pub.size() >= 10) ? pub.substr(0, 10) : pub;
                        note.body = winrt::to_string(obj.GetNamedString(L"body", L""));
                        std::string html = winrt::to_string(obj.GetNamedString(L"html_url", L""));
                        if (IsSafeGitHubReleaseUrl(html)) note.htmlUrl = std::move(html);
                        if (!note.version.empty()) notes.push_back(std::move(note));
                    }
                    ok = true;
                }
            }
        } catch (...) {
            ok = false;
        }

        if (callback) {
            callback(ok, std::move(notes), statusCode);
        }
    }).detach();
}

void DownloadAndVerifyUpdateAsync(
    std::string downloadUrl, std::string expectedSha256, std::string latestVersion,
    std::function<void(std::uint64_t downloadedBytes, std::uint64_t totalBytes)> onProgress,
    std::function<void(bool success, std::wstring downloadedExePath, std::string error)> onComplete) {
    static std::atomic<bool> s_downloading{false};
    if (s_downloading.exchange(true)) {
        return;
    }

    std::thread([downloadUrl = std::move(downloadUrl), expectedSha256 = NormalizeHexLower(expectedSha256),
                 latestVersion = std::move(latestVersion), onProgress = std::move(onProgress),
                 onComplete = std::move(onComplete)]() {
        struct DownloadGuard {
            std::atomic<bool>& flag;
            ~DownloadGuard() { flag.store(false); }
        } guard{s_downloading};

        auto fail = [&](std::string msg, const std::filesystem::path& partPath) {
            std::error_code ec;
            if (!partPath.empty()) std::filesystem::remove(partPath, ec);
            if (onComplete) onComplete(false, L"", std::move(msg));
        };

        if (!IsSafeGitHubDownloadUrl(downloadUrl)) {
            fail("Refusing update download from untrusted URL.", {});
            return;
        }
        if (expectedSha256.size() != 64) {
            fail("Release metadata is missing a valid SHA-256 digest.", {});
            return;
        }

        CleanupPendingUpdates();
        const std::filesystem::path updatesDir = GetPendingUpdatesDir();
        const std::string verTag = SanitizeVersionFilename(latestVersion);
        const bool isSetupAsset = StringToLower(downloadUrl).find("shellthumbssetup.exe") != std::string::npos;
        const std::string baseName = (isSetupAsset ? "ShellThumbsSetup-" : "ShellThumbs-") + verTag + ".exe";
        const std::filesystem::path finalPath = updatesDir / WideFromUtf8(baseName);
        const std::filesystem::path partPath = updatesDir / WideFromUtf8(baseName + ".part");

        const std::wstring wUrl = WideFromUtf8(downloadUrl);
        URL_COMPONENTSW uc{};
        uc.dwStructSize = sizeof(uc);
        wchar_t host[256]{};
        wchar_t path[2048]{};
        uc.lpszHostName = host;
        uc.dwHostNameLength = ARRAYSIZE(host);
        uc.lpszUrlPath = path;
        uc.dwUrlPathLength = ARRAYSIZE(path);
        if (!WinHttpCrackUrl(wUrl.c_str(), static_cast<DWORD>(wUrl.size()), 0, &uc) ||
            uc.nScheme != INTERNET_SCHEME_HTTPS) {
            fail("Invalid HTTPS download URL.", {});
            return;
        }

        const std::wstring wUa = WideFromUtf8("ShellThumbs/" + GetAppVersion());
        ScopedHInternet hSession(WinHttpOpen(wUa.c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
                                             WINHTTP_NO_PROXY_BYPASS, 0));
        if (!hSession) {
            fail("Failed to initialize WinHTTP session.", {});
            return;
        }
        WinHttpSetTimeouts(hSession, 5000, 10000, 10000, 60000);

        ScopedHInternet hConnect(WinHttpConnect(hSession, host, uc.nPort, 0));
        if (!hConnect) {
            fail("Failed to connect to download server.", {});
            return;
        }

        ScopedHInternet hRequest(WinHttpOpenRequest(hConnect, L"GET", path, nullptr, WINHTTP_NO_REFERER,
                                                    WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE));
        if (!hRequest) {
            fail("Failed to open download request.", {});
            return;
        }

        DWORD redirectPolicy = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
        WinHttpSetOption(hRequest, WINHTTP_OPTION_REDIRECT_POLICY, &redirectPolicy, sizeof(redirectPolicy));

        if (!WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
            !WinHttpReceiveResponse(hRequest, nullptr)) {
            fail("Failed to download update package from GitHub.", {});
            return;
        }

        DWORD statusCode = 0;
        DWORD statusSize = sizeof(statusCode);
        WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &statusSize, WINHTTP_NO_HEADER_INDEX);
        if (statusCode != 200) {
            fail(std::format("Download server returned HTTP {}.", statusCode), {});
            return;
        }

        std::uint64_t totalBytes = 0;
        wchar_t lenBuf[32]{};
        DWORD lenSize = sizeof(lenBuf);
        if (WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, lenBuf, &lenSize,
                                WINHTTP_NO_HEADER_INDEX)) {
            totalBytes = _wcstoui64(lenBuf, nullptr, 10);
        }

        // Cap update payload at 128 MB as a safety bound.
        constexpr std::uint64_t kMaxExeBytes = 128ULL * 1024 * 1024;
        if (totalBytes > kMaxExeBytes) {
            fail("Update package exceeds maximum expected size.", {});
            return;
        }

        ScopedBCryptHash hasher;
        if (BCryptCreateHash(BCRYPT_SHA256_ALG_HANDLE, &hasher.handle, nullptr, 0, nullptr, 0, 0) != 0) {
            fail("Failed to initialize SHA-256 verifier.", {});
            return;
        }

        std::ofstream outFile(partPath, std::ios::binary | std::ios::trunc);
        if (!outFile.is_open()) {
            fail("Failed to create temporary update file.", partPath);
            return;
        }

        std::vector<BYTE> buffer(65536);
        std::uint64_t downloaded = 0;
        DWORD avail = 0;
        while (WinHttpQueryDataAvailable(hRequest, &avail) && avail > 0) {
            DWORD toRead = static_cast<DWORD>(std::min<std::size_t>(avail, buffer.size()));
            DWORD read = 0;
            if (!WinHttpReadData(hRequest, buffer.data(), toRead, &read)) {
                outFile.close();
                fail("Network error while downloading update.", partPath);
                return;
            }
            if (read == 0) break;
            downloaded += read;
            if (downloaded > kMaxExeBytes) {
                outFile.close();
                fail("Update package exceeded maximum expected size.", partPath);
                return;
            }
            outFile.write(reinterpret_cast<const char*>(buffer.data()), read);
            if (!outFile) {
                outFile.close();
                fail("Disk write error while saving update.", partPath);
                return;
            }
            BCryptHashData(hasher.handle, buffer.data(), read, 0);
            if (onProgress) onProgress(downloaded, totalBytes);
        }
        outFile.close();

        if (downloaded == 0) {
            fail("Downloaded update file was empty.", partPath);
            return;
        }

        BYTE digest[32]{};
        if (BCryptFinishHash(hasher.handle, digest, sizeof(digest), 0) != 0) {
            fail("Failed to finalize SHA-256 verification.", partPath);
            return;
        }

        std::string actualHex;
        actualHex.reserve(64);
        for (BYTE b : digest) {
            char pair[3]{};
            std::snprintf(pair, sizeof(pair), "%02x", b);
            actualHex += pair;
        }
        if (actualHex != expectedSha256) {
            fail("SHA-256 verification failed. The downloaded file may be corrupted.", partPath);
            return;
        }

        if (!MoveFileExW(partPath.c_str(), finalPath.c_str(), MOVEFILE_REPLACE_EXISTING)) {
            fail("Failed to finalize downloaded update file.", partPath);
            return;
        }

        if (onComplete) {
            onComplete(true, finalPath.wstring(), "");
        }
    }).detach();
}

bool LaunchUpdateStage2(const std::wstring& downloadedExePath) {
    wchar_t currentExe[MAX_PATH]{};
    if (GetModuleFileNameW(nullptr, currentExe, ARRAYSIZE(currentExe)) == 0) {
        return false;
    }
    const std::filesystem::path currentPath(currentExe);
    const std::wstring fname = std::filesystem::path(downloadedExePath).filename().wstring();
    const bool isSetup = (_wcsnicmp(fname.c_str(), L"ShellThumbsSetup-", 17) == 0);

    std::wstring exeToRun = downloadedExePath;
    std::wstring params;
    if (isSetup) {
        params = std::format(L"/VERYSILENT /SUPPRESSMSGBOXES /NORESTART /CLOSEAPPLICATIONS /DIR=\"{}\"",
                             currentPath.parent_path().wstring());
    } else {
        // Copy the running updater to %TEMP% so replacement works even if the downloaded binary lacks --apply-update.
        std::error_code ec;
        const std::filesystem::path tempUpdater =
            std::filesystem::temp_directory_path(ec) /
            (L"ShellThumbs.Update." + std::to_wstring(GetCurrentProcessId()) + L".exe");
        if (!std::filesystem::copy_file(currentPath, tempUpdater, std::filesystem::copy_options::overwrite_existing,
                                        ec)) {
            return false;
        }
        exeToRun = tempUpdater.wstring();
        params = std::format(L"--replace-with \"{}\" \"{}\" {}", downloadedExePath, currentExe, GetCurrentProcessId());
    }

    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_FLAG_NO_UI;
    sei.lpFile = exeToRun.c_str();
    sei.lpParameters = params.c_str();
    sei.nShow = SW_SHOWNORMAL;
    return ShellExecuteExW(&sei) == TRUE;
}

bool ApplyUpdateStage2(const std::wstring& sourceExePath, const std::wstring& targetExePath, DWORD parentPid) {
    if (parentPid != 0) {
        HANDLE hParent = OpenProcess(SYNCHRONIZE, FALSE, parentPid);
        if (hParent) {
            WaitForSingleObject(hParent, 15000);
            CloseHandle(hParent);
        }
    }

    bool copied = false;
    for (int attempt = 0; attempt < 20; ++attempt) {
        if (CopyFileW(sourceExePath.c_str(), targetExePath.c_str(), FALSE)) {
            copied = true;
            break;
        }
        Sleep(200);
    }
    if (!copied) return false;

    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_FLAG_NO_UI;
    sei.lpFile = targetExePath.c_str();
    sei.lpParameters = L"--updated";
    sei.nShow = SW_SHOWNORMAL;
    return ShellExecuteExW(&sei) == TRUE;
}
#endif

} // namespace ShellThumbs::App
