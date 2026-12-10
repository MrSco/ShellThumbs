// SPDX-License-Identifier: MIT
#pragma once

#include <windows.h>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace ShellThumbs::App {

/// Returns the cached application version string (falls back to "1.0.0" for unpackaged builds).
std::string GetAppVersion();

#ifdef SHELLTHUMBS_ENABLE_UPDATE_CHECK
/// Detailed release metadata returned by `CheckGitHubUpdateDetailedAsync`.
struct GitHubUpdateInfo {
    bool success = false;
    bool updateAvailable = false;
    DWORD httpStatus = 0;
    std::string latestVersion;
    std::string releaseUrl;
    std::string downloadUrl;
    std::string expectedSha256;
    std::uint64_t assetSize = 0;
};

/// Summary of a GitHub Release entry for the in-app release notes viewer.
struct GitHubReleaseNote {
    std::string version;
    std::string publishedDate;
    std::string body;
    std::string htmlUrl;
};

/// Queries GitHub Releases asynchronously for the most recent `count` releases (up to 10).
void FetchGitHubReleaseNotesAsync(
    int count, std::function<void(bool success, std::vector<GitHubReleaseNote> notes, DWORD httpStatus)> callback);

/// Validates that `url` points to the official ShellThumbs GitHub repository before launching.
bool IsSafeGitHubReleaseUrl(std::string_view url);

/// Validates that `url` is an HTTPS asset download URL hosted by GitHub for ShellThumbs.
bool IsSafeGitHubDownloadUrl(std::string_view url);

/// Parses a semantic version string (up to 4 numeric parts) and optionally reports pre-release status.
std::vector<int> ParseVersionParts(const std::string& ver, bool* outIsPreRelease = nullptr);

/// Returns true if `latest` is strictly newer than `current`.
bool IsNewerVersion(const std::string& latest, const std::string& current);

/// Returns `%LOCALAPPDATA%\ShellThumbs\Updates`, creating it if necessary.
std::filesystem::path GetPendingUpdatesDir();

/// Best-effort cleanup of stale downloaded installers in `%LOCALAPPDATA%\ShellThumbs\Updates`.
void CleanupPendingUpdates();

/// Queries GitHub Releases asynchronously on a background thread and invokes `callback` with full asset metadata.
void CheckGitHubUpdateDetailedAsync(std::function<void(GitHubUpdateInfo)> callback);

/// Queries GitHub Releases asynchronously and invokes `callback` with summary status.
void CheckGitHubUpdateAsync(std::function<void(bool success, bool updateAvailable, std::string latestVersion,
                                               std::string releaseUrl, DWORD httpStatus)>
                                callback);

/// Downloads `downloadUrl` into `%LOCALAPPDATA%\ShellThumbs\Updates`, verifies its SHA-256 digest, and invokes
/// `onComplete`.
void DownloadAndVerifyUpdateAsync(
    std::string downloadUrl, std::string expectedSha256, std::string latestVersion,
    std::function<void(std::uint64_t downloadedBytes, std::uint64_t totalBytes)> onProgress,
    std::function<void(bool success, std::wstring downloadedExePath, std::string error)> onComplete);

/// Stage 1: launches the downloaded updater binary with `--apply-update` so it can replace the running exe after exit.
bool LaunchUpdateStage2(const std::wstring& downloadedExePath);

/// Stage 2: waits for `parentPid` to exit, replaces `targetExePath` with `sourceExePath`, and relaunches it.
bool ApplyUpdateStage2(const std::wstring& sourceExePath, const std::wstring& targetExePath, DWORD parentPid);
#endif

} // namespace ShellThumbs::App
