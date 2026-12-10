// SPDX-License-Identifier: MIT
// PlatformService.hpp: Win32 dialogs, clipboard, URL launch, backup inspection, and diagnostics log I/O.
#pragma once

#include <windows.h>
#include <optional>
#include <string>

namespace ShellThumbs::App {

/// Metadata describing an existing or missing settings backup file.
struct BackupFileInfo {
    bool exists = false;
    std::string statusText;
    std::string filenameText;
    std::string machineText;
    std::string createdText;
};

/// Result of reading the local ShellThumbs diagnostics log file.
struct DiagnosticsLogReadResult {
    bool hasEntries = false;
    std::string text;
};

/// Encapsulates OS/filesystem/shell side effects (dialogs, URL launching, backup I/O, diagnostics log I/O)
/// so UI page builders remain focused on declarative view construction.
class PlatformService {
  public:
    /// Opens a native folder-picker dialog owned by `owner` and returns the selected path in UTF-8.
    static std::optional<std::string> PickFolderUtf8(HWND owner, const wchar_t* title);
    /// Launches `url` in the default system browser via `ShellExecuteW`.
    static void OpenExternalUrl(const wchar_t* url);
    /// Launches a UTF-8 `url_u8` in the default system browser via `ShellExecuteW`.
    static void OpenExternalUrlUtf8(const std::string& url_u8);

    /// Returns the default backup directory under the user's Documents folder.
    static std::wstring GetDefaultBackupDir();
    /// Checks for `ShellThumbs-settings.json` in `backup_dir_u8` and returns display metadata.
    static BackupFileInfo InspectBackupFile(const std::string& backup_dir_u8);
    /// Exports current settings to `ShellThumbs-settings.json` inside `backup_dir_u8`.
    static bool ExportBackupToDir(const std::string& backup_dir_u8);
    /// Imports settings from `ShellThumbs-settings.json` inside `backup_dir_u8`.
    static bool ImportBackupFromDir(const std::string& backup_dir_u8);

    /// Reads `%LOCALAPPDATA%\ShellThumbs\diagnostics.log` and returns its contents.
    static DiagnosticsLogReadResult ReadDiagnosticsLog();
    /// Deletes `%LOCALAPPDATA%\ShellThumbs\diagnostics.log` if it exists.
    static void ClearDiagnosticsLog();
    /// Copies UTF-8 text to the Windows clipboard as `CF_UNICODETEXT`.
    static bool CopyTextToClipboard(HWND owner, const std::string& text_u8);
};

} // namespace ShellThumbs::App
