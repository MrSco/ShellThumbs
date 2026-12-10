// SPDX-License-Identifier: MIT
// MainWindow.cpp: ShellThumbs management window shell, navigation routing, and keyboard shortcuts.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <shellapi.h>
#include <winui/winui.hpp>
#include <chrono>
#include <memory>
#include <string>

#include "AppState.hpp"
#include "Localization.hpp"
#include "PlatformService.hpp"
#include "UpdateChecker.hpp"
#include "WindowUtils.hpp"
#include "pages/CustomizationsPage.hpp"
#include "pages/DiagnosticsPage.hpp"
#include "pages/FileSizePage.hpp"
#include "pages/FormatsPage.hpp"
#include "pages/SettingsPage.hpp"

using namespace ui;
using namespace ShellThumbs::App;

/// Initializes `AppState`, builds the Fluent NavigationView shell, and runs the Win32 message loop.
int RunShellThumbsApp(HINSTANCE, int) {
    AppState state;
    state.Initialize();

    ThemeRequest initial_theme_request;
    if (state.app_theme_mode.get() == 1)
        initial_theme_request.mode = ThemeMode::Light;
    else if (state.app_theme_mode.get() == 2)
        initial_theme_request.mode = ThemeMode::Dark;
    else
        initial_theme_request.mode = ThemeMode::System;

    const float main_w = 1060.0f;
    const float main_h = 780.0f;

    Window window{{
        .title = Loc::Tr("app.name", "ShellThumbs"),
        .size = {main_w, main_h},
        .theme = initial_theme_request,
        .backdrop = Backdrop::Mica,
        .style =
            {
                .resizable = true,
                .minimize_button = true,
                .maximize_button = true,
                .extend_content_into_title_bar = true,
            },
        .initial_state = WindowState::Maximized,
        .position = CalculateCenteredDips(main_w, main_h),
        .min_size = {700.0f, 520.0f},
        .icon = WindowIcon{.resource = "#1"},
    }};

    window.show();
    state.window = &window;
    state.window_ref = std::make_shared<WindowRef>(window.ref());
    if (window.layout_size().width > 0.0f) {
        state.window_width = window.layout_size().width;
    }

    window.on_tick([&window, &state](Duration) {
        const float w = window.layout_size().width;
        if (w > 0.0f && std::abs(w - state.window_width.get()) > 0.5f) {
            state.window_width = w;
        }
    });

    window.on_key_preview([&window, &state](const KeyEvent& e) {
        if (e.action != KeyAction::Down) return NotHandled;
        if (e.key == Key::F11) {
            window.toggle_fullscreen();
            return Handled;
        }
        // Only intercept Esc when search has text; otherwise let dialogs/popups close normally.
        if (e.key == Key::Escape && !state.search_text.get().empty()) {
            state.search_text = "";
            if (state.search_box_ctl) {
                state.search_box_ctl->set_text("");
            }
            window.blur();
            return Handled;
        }
        return NotHandled;
    });

    auto main_nav_frame = std::make_shared<Control<NavigationFrame>>();
    auto diag_drop_target = std::make_shared<Control<Border>>();

    auto make_formats_page = [&state]() -> Spec { return BuildFormatsPage(state); };
    auto make_custom_page = [&state]() -> Spec { return BuildCustomizationsPage(state); };
    auto make_filesize_page = [&state]() -> Spec { return BuildFileSizePage(state); };
    auto make_diagnostics_page = [&state]() -> Spec { return BuildDiagnosticsPage(state); };
    auto make_settings_page = [&state]() -> Spec { return BuildSettingsPage(state); };

    auto main_view = NavigationShell{
        .pane_width = 220.0f,
        .pane_display_mode = NavigationShellPaneDisplayMode::LeftCompact,
        .always_show_header = false,
        .settings_visible = true,
        .back_button_visible = AutoVisibility::Collapsed,
        .on_selection_changed =
            [main_nav_frame, diag_drop_target, &state, make_formats_page, make_settings_page, make_custom_page,
             make_filesize_page, make_diagnostics_page](const std::string& key) {
                if (!*main_nav_frame) return;
                if (key != "formats") {
                    state.search_text = "";
                }
                if (key == "formats") {
                    (*main_nav_frame)->navigate(make_formats_page, RisePageTransition{});
                } else if (key == "customizations") {
                    (*main_nav_frame)->navigate(make_custom_page, RisePageTransition{});
                } else if (key == "filesize") {
                    (*main_nav_frame)->navigate(make_filesize_page, RisePageTransition{});
                } else if (key == "diagnostics") {
                    (*main_nav_frame)->navigate(make_diagnostics_page, RisePageTransition{});
                    if (*diag_drop_target) {
                        (*diag_drop_target)->set_allow_drop(true);
                        (*diag_drop_target)->on_drag_over([](const DragEventArgs& e) -> DragResponse {
                            if (e.data.files.empty()) return {};
                            return {.operation = DataPackageOperation::Copy,
                                    .caption = Loc::Tr("nav.drag_drop_caption", "Test file in ShellThumbs")};
                        });
                        (*diag_drop_target)->on_drop([&state](const DragEventArgs& e) {
                            if (!e.data.files.empty()) {
                                RunDiagnosticsFileTest(state, e.data.files.front().wstring());
                            }
                        });
                    }
                } else if (key == "settings") {
                    (*main_nav_frame)->navigate(make_settings_page, RisePageTransition{});
                }
            },
        .content =
            Border{
                .control = *diag_drop_target,
                .content =
                    NavigationFrame{
                        .content_transitions = {NavigationTransition{}},
                        .control = *main_nav_frame,
                    },
            },
        .items =
            {
                NavItem{
                    .text = Loc::Tr("nav.formats", "Formats"),
                    .key = "formats",
                    .icon = IconGlyph{U'\uE8A9', "Segoe Fluent Icons", 16.0f},
                },
                NavItem{
                    .text = Loc::Tr("nav.customizations", "Customizations"),
                    .key = "customizations",
                    .icon = IconGlyph{U'\uE790', "Segoe Fluent Icons", 16.0f},
                },
                NavItem{
                    .text = Loc::Tr("nav.filesize", "File Size Limits"),
                    .key = "filesize",
                    .icon = IconGlyph{U'\uE8F1', "Segoe Fluent Icons", 16.0f},
                },
                NavItem{
                    .text = Loc::Tr("nav.diagnostics", "Diagnostics"),
                    .key = "diagnostics",
                    .icon = IconGlyph{U'\uE9D9', "Segoe Fluent Icons", 16.0f},
                },
            },
    };

    auto shell_root = Grid{
        .columns = {GridLength::fraction(1.0f)},
        .rows = {GridLength::auto_(), GridLength::fraction(1.0f)},
        .content =
            {
                Cell{.row = 0,
                     .content =
                         TitleBar{
                             .title = Loc::Tr("app.name", "ShellThumbs"),
                             .icon = AppState::GetAppIcon(),
                         }},
                Cell{.row = 1, .content = std::move(main_view)},
            },
    };

    window.set_content(std::move(shell_root));
    if (*main_nav_frame) {
        (*main_nav_frame)->navigate(make_formats_page, NoPageTransition{});
    }

#ifdef SHELLTHUMBS_ENABLE_UPDATE_CHECK
    ui::Subscription startup_update_sub;
    if (state.auto_check_updates.get()) {
        startup_update_sub = window.after(std::chrono::milliseconds(1500), [&state]() {
            CheckGitHubUpdateDetailedAsync([&state](GitHubUpdateInfo info) {
                auto* swPtr = state.window_ref->get();
                if (!swPtr) return;
                HWND hSw = reinterpret_cast<HWND>(swPtr->native_handle());
                if (!hSw || !IsWindow(hSw)) return;
                swPtr->post([&state, info = std::move(info)]() {
                    auto* wInner = state.window_ref->get();
                    if (!wInner || !info.success || !info.updateAvailable) return;
                    state.latest_update_info = info;
                    const bool canAutoUpdate = !info.downloadUrl.empty() && info.expectedSha256.size() == 64;
                    wInner->show_modal(Dialog{
                        .title = Loc::Tr("settings.update.avail_title", "Update Available"),
                        .default_button = DialogDefaultButton::Primary,
                        .primary = {.text = canAutoUpdate
                                                ? Loc::Tr("settings.update.avail_update_now", "Update Now")
                                                : Loc::Tr("settings.update.avail_primary", "Download Update")},
                        .close = {.text = Loc::Tr("settings.update.avail_close", "Later")},
                        .on_closed =
                            [&state](DialogResult res) {
                                if (res == DialogResult::Primary) {
                                    state.StartUpdateDownload(state.latest_update_info);
                                }
                            },
                        .content =
                            Text{
                                .text = Loc::Fmt("settings.update.avail_body",
                                                 "A new version ({}) is available on GitHub! You are currently "
                                                 "running version {}.",
                                                 info.latestVersion, GetAppVersion()),
                                .role = TextRole::Body,
                                .wrapping = TextWrapping::Wrap,
                            },
                    });
                });
            });
        });
    }
#endif

    return run(window);
}
