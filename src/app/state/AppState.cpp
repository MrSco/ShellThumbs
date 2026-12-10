// SPDX-License-Identifier: MIT
#include "AppState.hpp"
#include "FluentControls.hpp"
#include "Localization.hpp"
#include "PlatformService.hpp"
#include "Utf8.hpp"

#include <algorithm>
#include <cctype>
#include <format>
#include <span>

using namespace ui;

namespace ShellThumbs::App {

namespace {
std::wstring GuidToWString(const GUID& g) {
    wchar_t buf[40]{};
    StringFromGUID2(g, buf, ARRAYSIZE(buf));
    return std::wstring(buf);
}
} // namespace

int AppState::FormatModeFromState(const FormatItemState& f) {
    if (!f.isEnabled) return 0;
    if (f.supportsThumbnail && f.supportsPreview) {
        if (f.thumbnailEnabled && f.previewEnabled) return 1;
        if (f.thumbnailEnabled) return 2;
        if (f.previewEnabled) return 3;
        return 0;
    }
    return 1;
}

IconSource AppState::GetAppIcon() {
    static const std::optional<Bitmap> s_cachedBmp = []() -> std::optional<Bitmap> {
        try {
            HMODULE hMod = GetModuleHandleW(nullptr);
            HRSRC hRes = FindResourceW(hMod, MAKEINTRESOURCEW(101), MAKEINTRESOURCEW(10));
            if (hRes) {
                HGLOBAL hData = LoadResource(hMod, hRes);
                DWORD size = SizeofResource(hMod, hRes);
                const void* ptr = hData ? LockResource(hData) : nullptr;
                if (ptr && size > 0) {
                    return Bitmap::decode(std::span<const uint8_t>(static_cast<const uint8_t*>(ptr), size));
                }
            }
        } catch (...) {
        }
        return std::nullopt;
    }();
    if (s_cachedBmp && !s_cachedBmp->empty()) {
        return IconSource::image(*s_cachedBmp);
    }
    return IconGlyph{U'\uEB9F', "Segoe Fluent Icons", 16.0f};
}

void AppState::LoadSettingsFromRegistry() {
    svg_color_mode = NativeRegistryService::GetSettingInt(L"SvgColorMode", 1);
    uint32_t savedSvgRgb =
        static_cast<uint32_t>(NativeRegistryService::GetSettingInt(L"SvgColor", static_cast<int>(0xFFFFFF)));
    svg_color = Color::from_rgb((savedSvgRgb >> 16) & 0xFF, (savedSvgRgb >> 8) & 0xFF, savedSvgRgb & 0xFF);
    svg_max_size = NativeRegistryService::GetSettingInt(L"SvgMaxFileSizeMB", 3);
    design_max_size = NativeRegistryService::GetSettingInt(L"DesignMaxFileSizeMB", 3);
    model3d_max_size = NativeRegistryService::GetSettingInt(L"Model3dMaxFileSizeMB", 3);
    cad_max_size = NativeRegistryService::GetSettingInt(L"CadMaxFileSizeMB", 3);
    cnc_max_size = NativeRegistryService::GetSettingInt(L"CncMaxFileSizeMB", 3);
    media_max_size = NativeRegistryService::GetSettingInt(L"MediaMaxFileSizeMB", 3);
    raw_max_size = NativeRegistryService::GetSettingInt(L"RawMaxFileSizeMB", 3);
    markdown_theme = NativeRegistryService::GetSettingInt(L"MarkdownTheme", 0);
    markdown_font_size = NativeRegistryService::GetSettingInt(L"MarkdownFontSize", 1);
    markdown_load_github_assets = (NativeRegistryService::GetSettingInt(L"MarkdownLoadGithubAssets", 1) != 0);
    markdown_video_player = (NativeRegistryService::GetSettingInt(L"MarkdownVideoPlayer", 1) != 0);
    doc_max_size = NativeRegistryService::GetSettingInt(L"DocMaxFileSizeMB", 3);
    table_theme = NativeRegistryService::GetSettingInt(L"TableTheme", 0);
    table_max_rows = NativeRegistryService::GetSettingInt(L"TableMaxRows", 1);
    table_max_size = NativeRegistryService::GetSettingInt(L"TableMaxFileSizeMB", 3);
    font_max_size = NativeRegistryService::GetSettingInt(L"FontMaxFileSizeMB", 2);
    code_word_wrap = NativeRegistryService::GetSettingInt(L"CodeWordWrap", 1);
    code_line_numbers = NativeRegistryService::GetSettingInt(L"CodeLineNumbers", 0);
    code_font_family = NativeRegistryService::GetSettingInt(L"CodeFontFamily", 0);
    code_max_size = NativeRegistryService::GetSettingInt(L"CodeMaxFileSizeMB", 2);

    code_files_enabled = NativeRegistryService::IsCodeFormatsEnabled();
    skip_network_paths = (NativeRegistryService::GetSettingInt(L"SkipNetworkPaths", 0) != 0);
    skip_cloud_placeholders = (NativeRegistryService::GetSettingInt(L"SkipCloudPlaceholders", 1) != 0);
    excluded_folders_u8 = Utf8FromWide(NativeRegistryService::GetSettingString(L"ExcludedFolders", L""));
    diagnostics_logging = (NativeRegistryService::GetSettingInt(L"DiagnosticsLogging", 1) != 0);
    app_theme_mode = NativeRegistryService::GetSettingInt(L"AppTheme", 0);
    auto_check_updates = (NativeRegistryService::GetSettingInt(L"AutoCheckUpdates", 1) != 0);
}

void AppState::Initialize() {
    Loc::Initialize();
    const auto& descriptors = FormatRegistry::GetAllFormats();
    formats.reserve(descriptors.size());
    for (const auto& d : descriptors) {
        FormatItemState f;
        f.extension = d.extension;
        f.displayName = d.displayName;
        f.thumbnailClsid = GuidToWString(d.clsidThumbnail);
        f.previewClsid = GuidToWString(d.clsidPreview);
        f.supportsThumbnail = (d.clsidThumbnail != CLSID_NULL);
        f.supportsPreview = (d.clsidPreview != CLSID_NULL);
        NativeRegistryService::RefreshFormatState(f);
        formats.push_back(std::move(f));
    }

    LoadSettingsFromRegistry();

    format_toggles.reserve(formats.size());
    for (const auto& f : formats) {
        format_toggles.push_back(std::make_unique<Property<int>>(FormatModeFromState(f)));
    }

    for (std::size_t i = 0; i < descriptors.size(); ++i) {
        const int idx = static_cast<int>(i);
        switch (descriptors[i].category) {
        case FormatCategory::Svg:
            svg_indices.push_back(idx);
            break;
        case FormatCategory::Vector:
            vector_indices.push_back(idx);
            break;
        case FormatCategory::Mesh3D:
            mesh_indices.push_back(idx);
            break;
        case FormatCategory::Cad:
            cad_indices.push_back(idx);
            break;
        case FormatCategory::Cnc:
            cnc_indices.push_back(idx);
            break;
        case FormatCategory::Media:
            media_indices.push_back(idx);
            break;
        case FormatCategory::Raw:
            raw_indices.push_back(idx);
            break;
        case FormatCategory::Document:
            doc_indices.push_back(idx);
            break;
        case FormatCategory::Table:
            table_indices.push_back(idx);
            break;
        case FormatCategory::Font:
            font_indices.push_back(idx);
            break;
        }
    }

    RecountActive();
    UpdateMasterToggles();
    RefreshConflicts();
}

void AppState::RecountActive() {
    int count = 0;
    for (const auto& f : formats) {
        if (f.isEnabled) ++count;
    }
    total_active = count;
}

void AppState::UpdateMasterToggles() {
    auto check_any_active = [&](const std::vector<int>& indices) -> bool {
        for (int idx : indices) {
            if (idx >= 0 && idx < static_cast<int>(formats.size()) && formats[idx].isEnabled) {
                return true;
            }
        }
        return false;
    };
    svg_master = check_any_active(svg_indices);
    vector_master = check_any_active(vector_indices);
    mesh_master = check_any_active(mesh_indices);
    cad_master = check_any_active(cad_indices);
    cnc_master = check_any_active(cnc_indices);
    media_master = check_any_active(media_indices);
    raw_master = check_any_active(raw_indices);
    doc_master = check_any_active(doc_indices);
    table_master = check_any_active(table_indices);
    font_master = check_any_active(font_indices);
    code_general_master = NativeRegistryService::IsCodeGroupEnabled(ShellThumbs::CodeGroup::Programming);
    code_shell_master = NativeRegistryService::IsCodeGroupEnabled(ShellThumbs::CodeGroup::ShellScripts);
    code_config_master = NativeRegistryService::IsCodeGroupEnabled(ShellThumbs::CodeGroup::ConfigData);
    code_master = (code_general_master.get() || code_shell_master.get() || code_config_master.get());
    code_files_enabled = code_master.get();
}

void AppState::RefreshConflicts() {
    detected_conflicts = NativeRegistryService::DetectConflicts(formats);
    conflicts_count = static_cast<int>(detected_conflicts.size());
}

void AppState::ReloadAllSettings() {
    LoadSettingsFromRegistry();
    int new_theme = app_theme_mode.get();
    if (window) {
        ThemeRequest req;
        if (new_theme == 1)
            req.mode = ThemeMode::Light;
        else if (new_theme == 2)
            req.mode = ThemeMode::Dark;
        else
            req.mode = ThemeMode::System;
        window->set_theme(req);
    }

    for (std::size_t i = 0; i < formats.size(); ++i) {
        NativeRegistryService::RefreshFormatState(formats[i]);
        *format_toggles[i] = FormatModeFromState(formats[i]);
    }
    code_files_enabled = NativeRegistryService::IsCodeFormatsEnabled();
    RecountActive();
    UpdateMasterToggles();
    RefreshConflicts();

    if (window) {
        HWND hMain = reinterpret_cast<HWND>(window->native_handle());
        if (hMain && IsWindow(hMain)) {
            RedrawWindow(hMain, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_UPDATENOW);
        }
    }
}

void AppState::UpdateSearchText(const std::string& text) {
    ui::Property<bool>* expanders[11] = {
        &is_svg_expanded,   &is_vector_expanded, &is_mesh3d_expanded, &is_cad_expanded,
        &is_cnc_expanded,   &is_media_expanded,  &is_raw_expanded,    &is_doc_expanded,
        &is_table_expanded, &is_font_expanded,   &is_code_expanded,
    };
    const bool hasQuery = !text.empty();
    if (hasQuery && !is_search_expanding) {
        for (size_t i = 0; i < 11; ++i) {
            saved_expander_states[i] = expanders[i]->get();
            *expanders[i] = true;
        }
        is_search_expanding = true;
    } else if (!hasQuery && is_search_expanding) {
        for (size_t i = 0; i < 11; ++i) {
            *expanders[i] = saved_expander_states[i];
        }
        is_search_expanding = false;
    }
    search_text = text;
}

void AppState::ShowPurgeCacheDialog(Window& host_win) {
    auto res = NativeRegistryService::PurgeThumbnailCache();
    std::string msg =
        Loc::Fmt("dialog.purge.body",
                 "Deleted {} unlocked cache file(s) and notified Windows File Explorer to refresh thumbnails.",
                 res.deletedFiles);
    if (res.lockedFiles > 0) {
        msg += Loc::Fmt("dialog.purge.locked_note",
                        "\n\n{} cache database(s) are currently locked by Explorer. Use 'Restart Explorer' if "
                        "old thumbnails still appear.",
                        res.lockedFiles);
    }
    host_win.show_modal(Dialog{
        .title = Loc::Tr("dialog.purge.title", "Thumbnail Cache Purged"),
        .close = {.text = Loc::Tr("common.ok", "OK")},
        .content =
            Text{
                .text = msg,
                .role = TextRole::Body,
                .wrapping = TextWrapping::Wrap,
            },
    });
}

void AppState::ShowConflictScanDialog(Window& host_win) {
    RefreshConflicts();
    if (detected_conflicts.empty()) {
        host_win.show_modal(Dialog{
            .title = Loc::Tr("dialog.conflict_scan.title", "Handler Conflict Scan"),
            .close = {.text = Loc::Tr("common.ok", "OK")},
            .content =
                Text{
                    .text =
                        Loc::Tr("dialog.conflict_scan.none", "No conflicts found. Other apps and Windows defaults are "
                                                             "not overriding any of your enabled ShellThumbs formats."),
                    .role = TextRole::Body,
                    .wrapping = TextWrapping::Wrap,
                },
        });
        return;
    }
    std::string details =
        Loc::Tr("dialog.conflict_resolve.intro",
                "Another app or Windows default is currently overriding ShellThumbs for these formats. "
                "Select \"Use ShellThumbs\" to switch them back to ShellThumbs in File Explorer:\n\n");
    std::size_t maxLines = (std::min)(detected_conflicts.size(), std::size_t{12});
    for (std::size_t i = 0; i < maxLines; ++i) {
        const auto& c = detected_conflicts[i];
        details += std::format("\xE2\x80\xA2 {}  \xE2\x80\x94  {} ({})\n", Utf8FromWide(c.extension),
                               Utf8FromWide(c.handlerLabel), Utf8FromWide(c.sourceKey));
    }
    if (detected_conflicts.size() > maxLines) {
        details += Loc::Fmt("dialog.conflict_scan.more", "...and {} more.", detected_conflicts.size() - maxLines);
    }
    host_win.show_modal(Dialog{
        .title = Loc::Tr("dialog.conflict_resolve.title", "Conflicting File Handlers Found"),
        .default_button = DialogDefaultButton::Primary,
        .primary = {.text = Loc::Tr("dialog.conflict_resolve.primary", "Use ShellThumbs")},
        .close = {.text = Loc::Tr("common.cancel", "Cancel")},
        .on_closed =
            [&host_win, this](DialogResult res) {
                if (res == DialogResult::Primary) {
                    int resolved = NativeRegistryService::ResolveConflicts(formats);
                    RefreshConflicts();
                    host_win.show_modal(Dialog{
                        .title = Loc::Tr("dialog.conflict_resolved.title", "Switched to ShellThumbs"),
                        .close = {.text = Loc::Tr("common.ok", "OK")},
                        .content =
                            Text{
                                .text = Loc::Fmt(
                                    "dialog.conflict_resolved.body",
                                    "Updated {} format(s) to use ShellThumbs in File Explorer.\n\n"
                                    "If old thumbnails or previews still appear, try Purge Cache or Restart Explorer.",
                                    resolved),
                                .role = TextRole::Body,
                                .wrapping = TextWrapping::Wrap,
                            },
                    });
                }
            },
        .content =
            Text{
                .text = details,
                .role = TextRole::Body,
                .wrapping = TextWrapping::Wrap,
            },
    });
}

#ifdef SHELLTHUMBS_ENABLE_UPDATE_CHECK
void AppState::StartUpdateDownload(const GitHubUpdateInfo& info) {
    if (info.downloadUrl.empty() || info.expectedSha256.size() != 64) {
        if (IsSafeGitHubReleaseUrl(info.releaseUrl)) {
            PlatformService::OpenExternalUrlUtf8(info.releaseUrl);
        }
        return;
    }

    update_status_text = Loc::Tr("settings.update.downloading", "Downloading update...");
    DownloadAndVerifyUpdateAsync(
        info.downloadUrl, info.expectedSha256, info.latestVersion,
        [this](std::uint64_t done, std::uint64_t total) {
            auto* pWin = window_ref ? window_ref->get() : nullptr;
            if (!pWin) return;
            pWin->post([this, done, total]() {
                if (total > 0) {
                    int pct = static_cast<int>((done * 100ULL) / total);
                    update_status_text = Loc::Fmt("settings.update.downloading_pct", "Downloading... {}%", pct);
                } else {
                    update_status_text =
                        Loc::Fmt("settings.update.downloading_kb", "Downloading... {} KB", done / 1024ULL);
                }
            });
        },
        [this, releaseUrl = info.releaseUrl](bool ok, std::wstring downloadedPath, std::string err) {
            auto* pWin = window_ref ? window_ref->get() : nullptr;
            if (!pWin) return;
            pWin->post([this, ok, downloadedPath = std::move(downloadedPath), err = std::move(err), releaseUrl]() {
                update_status_text = "";
                auto* wInner = window_ref ? window_ref->get() : nullptr;
                if (!wInner) return;
                if (ok && LaunchUpdateStage2(downloadedPath)) {
                    HWND hMain = reinterpret_cast<HWND>(wInner->native_handle());
                    if (hMain && IsWindow(hMain)) {
                        PostMessageW(hMain, WM_CLOSE, 0, 0);
                    }
                    return;
                }
                wInner->show_modal(Dialog{
                    .title = Loc::Tr("settings.update.install_fail_title", "Update Failed"),
                    .primary = {.text = Loc::Tr("settings.update.open_release", "Open Release Page")},
                    .close = {.text = Loc::Tr("common.close", "Close")},
                    .on_closed =
                        [releaseUrl](DialogResult r) {
                            if (r == DialogResult::Primary && IsSafeGitHubReleaseUrl(releaseUrl)) {
                                PlatformService::OpenExternalUrlUtf8(releaseUrl);
                            }
                        },
                    .content =
                        Text{
                            .text = err.empty() ? Loc::Tr("settings.update.install_fail_msg",
                                                          "Could not install the downloaded update.")
                                                : err,
                            .role = TextRole::Body,
                            .wrapping = TextWrapping::Wrap,
                        },
                });
            });
        });
}
#endif

} // namespace ShellThumbs::App
