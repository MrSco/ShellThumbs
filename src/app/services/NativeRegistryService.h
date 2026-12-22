// SPDX-License-Identifier: MIT
// NativeRegistryService.h: HKCU Shell extension registration, conflict detection, and settings API.
#pragma once
#include <windows.h>
#include <string>
#include <vector>
#include "CodeExtensions.h"

namespace ShellThumbs {

/// Represents the registration and capability state of a single file format.
struct FormatItemState {
    std::wstring extension;      // e.g. L".svg"
    std::wstring displayName;    // e.g. L"SVG Vector Graphic"
    std::wstring thumbnailClsid; // e.g. L"{C5A6915C-3419-4A73-A3B7-A0E000000001}"
    std::wstring previewClsid;   // e.g. L"{B2D9D558-89B7-4FE2-841A-A0E000000001}"
    bool supportsThumbnail = true;
    bool supportsPreview = true;
    bool thumbnailEnabled = false;
    bool previewEnabled = false;
    bool isEnabled = false;
};

/// Describes a third-party ShellEx handler that shadows ShellThumbs for an extension.
struct FormatConflict {
    std::wstring extension;
    std::wstring conflictingClsid;
    std::wstring handlerLabel;
    std::wstring sourceKey;
};

/// Summary of deleted and locked cache files from a thumbnail/icon cache purge.
struct CachePurgeResult {
    int deletedFiles = 0;
    int lockedFiles = 0;
};

// Manages HKCU Windows Shell registration, conflict detection, thumbnail cache invalidation,
// and persistent engine settings for ShellThumbs.
class NativeRegistryService {
  public:
    // Resolves (and extracts if needed) the embedded ShellThumbs.dll path used for COM registration.
    static std::wstring GetTargetDllPath();
    // Refreshes `thumbnailEnabled`, `previewEnabled`, and `isEnabled` from HKCU.
    static void RefreshFormatState(FormatItemState& fmt);
    // Returns true if another (non-ShellThumbs) thumbnail provider is registered for `ext`.
    static bool HasExternalThumbnailProvider(const std::wstring& ext, const std::wstring& ourClsid);
    // Scans all formats for third-party ShellEx overrides that shadow ShellThumbs.
    static std::vector<FormatConflict> DetectConflicts(const std::vector<FormatItemState>& formats);
    // Re-registers ShellThumbs over detected conflicts and returns the number of resolved formats.
    static int ResolveConflicts(std::vector<FormatItemState>& formats);
    // Deletes Windows thumbcache_*.db / iconcache_*.db files and notifies Explorer to refresh.
    static CachePurgeResult PurgeThumbnailCache();
    /// Exports all ShellThumbs settings and format states to a JSON file at `filePath`.
    static bool ExportSettingsToFile(const std::wstring& filePath);
    /// Imports ShellThumbs settings and format states from a JSON file at `filePath`.
    static bool ImportSettingsFromFile(const std::wstring& filePath);
    /// Resets all persistent ShellThumbs settings in HKCU to their defaults.
    static void ResetAllSettings();
    /// Enables or disables both thumbnail and preview handlers for `fmt` in HKCU.
    static void SetFormatEnabled(FormatItemState& fmt, bool enable, bool force = false,
                                 const std::wstring& cachedDllPath = L"");
    /// Independently enables or disables thumbnail and preview handlers for `fmt` in HKCU.
    static void SetFormatHandlers(FormatItemState& fmt, bool enableThumb, bool enablePreview, bool force = false,
                                  const std::wstring& cachedDllPath = L"");
    /// Returns true if any code/script extension group is currently registered.
    static bool IsCodeFormatsEnabled();
    /// Enables or disables all code/script extension groups in HKCU.
    static void SetCodeFormatsEnabled(bool enable);
    /// Returns true if the specified `CodeGroup` bucket is currently registered.
    static bool IsCodeGroupEnabled(CodeGroup group);
    /// Enables or disables all extensions in the specified `CodeGroup` bucket.
    static void SetCodeGroupEnabled(CodeGroup group, bool enable);
    /// Registers ShellThumbs handlers for all `formats` in HKCU.
    static void InstallAllFormats(std::vector<FormatItemState>& formats);
    /// Unregisters ShellThumbs handlers for all `formats` from HKCU.
    static void UninstallAllFormats(std::vector<FormatItemState>& formats);
    /// Broadcasts `SHCNE_ASSOCCHANGED` to notify Windows Explorer of association changes.
    static void NotifyShell();
    /// Broadcasts `WM_SETTINGCHANGE` and optionally notifies the shell of association changes.
    static void NotifySettingsChanged(bool notifyShell = false);
    /// Terminates and restarts `explorer.exe` to apply shell extension changes immediately.
    static void RestartExplorer();
    /// Queries registered ProgIDs associated with `ext` in HKCU/HKCR.
    static std::vector<std::wstring> QueryProgIds(const std::wstring& ext);
    /// Reads a DWORD setting from the ShellThumbs HKCU settings key, returning `defaultValue` if absent.
    static int GetSettingInt(const std::wstring& name, int defaultValue);
    /// Writes a DWORD setting to the ShellThumbs HKCU settings key.
    static void SetSettingInt(const std::wstring& name, int value);
    /// Reads a string setting from the ShellThumbs HKCU settings key, returning `defaultValue` if absent.
    static std::wstring GetSettingString(const std::wstring& name, const std::wstring& defaultValue);
    /// Writes a string setting to the ShellThumbs HKCU settings key.
    static void SetSettingString(const std::wstring& name, const std::wstring& value);
    /// Overrides the HKCU settings registry subkey path for isolated unit testing.
    static void SetSettingsSubkeyForTest(const wchar_t* subkey);

  private:
    /// Recursively deletes `subkey` under `root`.
    static void DeleteSubKeyTree(HKEY root, const std::wstring& subkey);
    /// Writes a `REG_SZ` value to `root\subkey`, creating the key if needed.
    static bool SetRegString(HKEY root, const std::wstring& subkey, const wchar_t* valueName,
                             const std::wstring& value);
    /// Writes a `REG_DWORD` value to `root\subkey`, creating the key if needed.
    static bool SetRegDword(HKEY root, const std::wstring& subkey, const wchar_t* valueName, DWORD value);
    /// Points a preview handler's CLSID key at our own host, which keeps Windows' sandbox on.
    static void UseOwnPreviewHost(const std::wstring& clsidKey);
    /// Reads a `REG_SZ` value from `root\subkey`, returning an empty string if missing.
    static std::wstring GetRegString(HKEY root, const std::wstring& subkey, const wchar_t* valueName = nullptr);
    /// Returns true if `clsid` belongs to any format or code handler in `FormatRegistry`.
    static bool IsOurClsid(const std::wstring& clsid);
    /// Removes any legacy ShellThumbs ShellEx entries under `UserChoice` ProgIDs.
    static void CleanAllOurProgIdShellEx();
};

} // namespace ShellThumbs
