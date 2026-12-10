// SPDX-License-Identifier: MIT
#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <winui/winui.hpp>
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "CodeExtensions.h"
#include "FormatRegistry.h"
#include "NativeRegistryService.h"
#include "UpdateChecker.hpp"

namespace ShellThumbs::App {

/// Central reactive application state shared across UI pages and dialogs.
struct AppState {
    std::vector<FormatItemState> formats;
    std::vector<std::unique_ptr<ui::Property<int>>> format_toggles;

    ui::Property<std::string> search_text{""};
    ui::Control<ui::AutoSuggestBox> search_box_ctl{};
    ui::Property<std::size_t> active_filter_chip{0};
    ui::Property<int> total_active{0};

    std::vector<FormatConflict> detected_conflicts;
    ui::Property<int> conflicts_count{0};

    // Expander states
    ui::Property<bool> is_svg_expanded{false};
    ui::Property<bool> is_vector_expanded{false};
    ui::Property<bool> is_mesh3d_expanded{false};
    ui::Property<bool> is_cad_expanded{false};
    ui::Property<bool> is_cnc_expanded{false};
    ui::Property<bool> is_media_expanded{false};
    ui::Property<bool> is_raw_expanded{false};
    ui::Property<bool> is_doc_expanded{false};
    ui::Property<bool> is_table_expanded{false};
    ui::Property<bool> is_font_expanded{false};
    ui::Property<bool> is_code_expanded{false};
    bool is_search_expanding{false};
    std::array<bool, 11> saved_expander_states{};

    // Format & rendering settings
    ui::Property<int> svg_color_mode{1};
    ui::Property<ui::Color> svg_color{ui::Color::from_rgb(0xFF, 0xFF, 0xFF)};
    ui::Property<int> svg_max_size{3};
    ui::Property<int> design_max_size{3};
    ui::Property<int> model3d_max_size{3};
    ui::Property<int> cad_max_size{3};
    ui::Property<int> cnc_max_size{3};
    ui::Property<int> media_max_size{3};
    ui::Property<int> raw_max_size{3};
    ui::Property<int> markdown_theme{0};
    ui::Property<int> markdown_font_size{1};
    ui::Property<bool> markdown_load_github_assets{true};
    ui::Property<bool> markdown_video_player{true};
    ui::Property<int> doc_max_size{3};
    ui::Property<int> table_theme{0};
    ui::Property<int> table_max_rows{1};
    ui::Property<int> table_max_size{3};
    ui::Property<int> font_max_size{2};
    ui::Property<int> code_word_wrap{1};
    ui::Property<int> code_line_numbers{0};
    ui::Property<int> code_font_family{0};
    ui::Property<int> code_max_size{2};

    ui::Property<bool> code_files_enabled{false};
    ui::Property<bool> skip_network_paths{false};
    ui::Property<bool> skip_cloud_placeholders{true};
    ui::Property<std::string> excluded_folders_u8{""};
    ui::Property<bool> diagnostics_logging{true};
    ui::Property<int> app_theme_mode{0};

    // Category index lists
    std::vector<int> svg_indices;
    std::vector<int> vector_indices;
    std::vector<int> mesh_indices;
    std::vector<int> cad_indices;
    std::vector<int> cnc_indices;
    std::vector<int> media_indices;
    std::vector<int> raw_indices;
    std::vector<int> doc_indices;
    std::vector<int> table_indices;
    std::vector<int> font_indices;

    // Master toggles
    ui::Property<bool> svg_master{false};
    ui::Property<bool> vector_master{false};
    ui::Property<bool> mesh_master{false};
    ui::Property<bool> cad_master{false};
    ui::Property<bool> cnc_master{false};
    ui::Property<bool> media_master{false};
    ui::Property<bool> raw_master{false};
    ui::Property<bool> doc_master{false};
    ui::Property<bool> table_master{false};
    ui::Property<bool> font_master{false};
    ui::Property<bool> code_general_master{false};
    ui::Property<bool> code_shell_master{false};
    ui::Property<bool> code_config_master{false};
    ui::Property<bool> code_master{false};

    // Diagnostics & tester reactive state
    ui::Property<std::string> tester_file_path{""};
    ui::Property<std::string> tester_result_summary{"Drop a file onto this window or click Browse File to test."};
    ui::Property<ui::ImageSource> tester_thumb_source{ui::Bitmap{}};
    ui::Property<std::string> diag_conflicts_summary{""};
    ui::Property<std::string> diag_log_text{""};
    ui::Property<bool> diag_log_has_entries{false};

    // Host window pointers (set once Window is created in RunShellThumbsApp)
    ui::Window* window = nullptr;
    std::shared_ptr<ui::WindowRef> window_ref;
    ui::Property<float> window_width{1060.0f};

    // Auto-update reactive state
    ui::Property<bool> auto_check_updates{true};
    ui::Property<std::string> update_status_text{""};
#ifdef SHELLTHUMBS_ENABLE_UPDATE_CHECK
    GitHubUpdateInfo latest_update_info{};

    /// Downloads, SHA-256 verifies, and launches the Stage-2 updater for `info` (or opens `releaseUrl` as fallback).
    void StartUpdateDownload(const GitHubUpdateInfo& info);
#endif

    /// Maps a `FormatItemState` to its ComboBox index (0=Off, 1=Both/Single, 2=Thumb Only, 3=Preview Only).
    static int FormatModeFromState(const FormatItemState& f);
    /// Loads and caches the embedded application icon from `RCDATA 101`.
    static ui::IconSource GetAppIcon();

    /// Populates `formats`, category index lists, master toggles, and initial settings from HKCU.
    void Initialize();
    /// Recomputes `total_active` from the enabled primary formats in `formats`.
    void RecountActive();
    /// Synchronizes category master toggles and code-group toggles with `formats`.
    void UpdateMasterToggles();
    /// Scans for third-party ShellEx conflicts and updates `detected_conflicts` and `conflicts_count`.
    void RefreshConflicts();
    /// Reloads all persistent settings from HKCU into reactive `Property<T>` fields.
    void ReloadAllSettings();
    /// Updates `search_text` and auto-expands all category expanders while searching, restoring them when cleared.
    void UpdateSearchText(const std::string& text);
    /// Displays a confirmation dialog to purge the Windows thumbnail/icon cache and restart Explorer.
    void ShowPurgeCacheDialog(ui::Window& host_win);
    /// Displays a conflict scan summary and optional one-click resolution dialog.
    void ShowConflictScanDialog(ui::Window& host_win);

  private:
    void LoadSettingsFromRegistry();
};

} // namespace ShellThumbs::App
