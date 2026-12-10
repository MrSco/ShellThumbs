// SPDX-License-Identifier: MIT
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <winui/winui.hpp>
#include <algorithm>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "FluentControls.hpp"
#include "SettingsPage.hpp"
#include "Localization.hpp"
#include "PlatformService.hpp"
#include "UpdateChecker.hpp"
#include "Utf8.hpp"

using namespace ui;

namespace ShellThumbs::App {

Spec BuildSettingsPage(AppState& state) {
    SpecList settings_sections;

    // 1. Appearance & behavior
    settings_sections.push_back(Text{
        .text = Loc::Tr("settings.section.appearance", "Appearance & behavior"),
        .role = TextRole::BodyStrong,
        .margin = Edges{.top = 0.0f, .bottom = 8.0f},
    });

    settings_sections.push_back(SettingsCard{
        .header = Loc::Tr("settings.theme.header", "App theme"),
        .description = Loc::Tr("settings.theme.desc", "Select which app theme to display"),
        .icon = IconGlyph{U'\uE790', "Segoe Fluent Icons", 18.0f},
        .content =
            ComboBox{
                .items = {Loc::Tr("settings.theme.opt_system", "Use System Default"),
                          Loc::Tr("settings.theme.opt_light", "Light"), Loc::Tr("settings.theme.opt_dark", "Dark")},
                .selected_index =
                    ui::bind(state.app_theme_mode,
                             [](int m) -> std::optional<std::size_t> { return static_cast<std::size_t>(m); }),
                .width = 160.0f,
                .on_selection_changed =
                    [&state](std::optional<std::size_t> opt) {
                        if (!opt) return;
                        int selected = static_cast<int>(*opt);
                        state.app_theme_mode = selected;
                        NativeRegistryService::SetSettingInt(L"AppTheme", selected);

                        ThemeRequest req;
                        if (selected == 1)
                            req.mode = ThemeMode::Light;
                        else if (selected == 2)
                            req.mode = ThemeMode::Dark;
                        else
                            req.mode = ThemeMode::System;

                        if (state.window) {
                            state.window->set_theme(req);
                            HWND hSw = reinterpret_cast<HWND>(state.window->native_handle());
                            if (hSw && IsWindow(hSw)) {
                                RedrawWindow(hSw, nullptr, nullptr,
                                             RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_UPDATENOW);
                            }
                        }
                    },
            },
    });

    // 1.3 Exclusions (Folder, Network & Cloud Placeholders)
    settings_sections.push_back(Text{
        .text = Loc::Tr("settings.section.exclusions", "Exclusions"),
        .role = TextRole::BodyStrong,
        .margin = Edges{.top = 24.0f, .bottom = 8.0f},
    });

    settings_sections.push_back(SettingsCard{
        .header = Loc::Tr("settings.net.header", "Skip network & UNC paths"),
        .description =
            Loc::Tr("settings.net.desc",
                    "Do not generate thumbnails or previews for files on mapped network drives or \\\\UNC shares"),
        .icon = IconGlyph{U'\uE968', "Segoe Fluent Icons", 18.0f},
        .content = FluentToggle(state.skip_network_paths,
                                [&state](bool on) {
                                    state.skip_network_paths = on;
                                    NativeRegistryService::SetSettingInt(L"SkipNetworkPaths", on ? 1 : 0);
                                    NativeRegistryService::NotifySettingsChanged(false);
                                }),
    });

    settings_sections.push_back(SettingsCard{
        .header = Loc::Tr("settings.cloud.header", "Skip cloud-only placeholders"),
        .description =
            Loc::Tr("settings.cloud.desc", "Avoid triggering OneDrive or Dropbox downloads for online-only files"),
        .icon = IconGlyph{U'\uE753', "Segoe Fluent Icons", 18.0f},
        .content = FluentToggle(state.skip_cloud_placeholders,
                                [&state](bool on) {
                                    state.skip_cloud_placeholders = on;
                                    NativeRegistryService::SetSettingInt(L"SkipCloudPlaceholders", on ? 1 : 0);
                                    NativeRegistryService::NotifySettingsChanged(false);
                                }),
    });

    auto parse_excluded_folders = [](const std::string& raw) -> std::vector<std::string> {
        std::vector<std::string> out;
        std::size_t start = 0;
        while (start <= raw.size()) {
            std::size_t semi = raw.find(';', start);
            std::string token = (semi == std::string::npos) ? raw.substr(start) : raw.substr(start, semi - start);
            while (!token.empty() && (token.front() == ' ' || token.front() == '\t'))
                token.erase(token.begin());
            while (!token.empty() && (token.back() == ' ' || token.back() == '\t'))
                token.pop_back();
            if (!token.empty()) out.push_back(std::move(token));
            if (semi == std::string::npos) break;
            start = semi + 1;
        }
        return out;
    };
    auto save_excluded_folders = [&state](const std::vector<std::string>& list) {
        std::string joined;
        for (std::size_t i = 0; i < list.size(); ++i) {
            if (i > 0) joined += ';';
            joined += list[i];
        }
        state.excluded_folders_u8 = joined;
        NativeRegistryService::SetSettingString(L"ExcludedFolders", WideFromUtf8(joined));
        NativeRegistryService::NotifySettingsChanged(false);
    };

    static Property<bool> is_exclusions_expanded{false};
    settings_sections.push_back(
        SettingsExpander{
            .header = Loc::Tr("settings.folders.header", "Excluded folders"),
            .description =
                Loc::Tr("settings.folders.desc", "Skip thumbnail and preview generation inside specific directories"),
            .icon = IconGlyph{U'\uE8F4', "Segoe Fluent Icons", 18.0f},
            .is_expanded = is_exclusions_expanded,
            .header_content =
                HorizontalStack{
                    .spacing = 8.0f,
                    .child_alignment = Alignment::Center,
                    .content =
                        {
                            Button{
                                .variant = ButtonVariant::Neutral,
                                .padding = Symmetric{.horizontal = 12.0f, .vertical = 0.0f},
                                .height = 32.0f,
                                .on_click =
                                    [&state, parse_excluded_folders, save_excluded_folders] {
                                        HWND owner = state.window
                                                         ? reinterpret_cast<HWND>(state.window->native_handle())
                                                         : nullptr;
                                        std::wstring pickTitle =
                                            Loc::TrW("settings.folders.pick_title", L"Select Folder to Exclude");
                                        if (auto picked = PlatformService::PickFolderUtf8(owner, pickTitle.c_str())) {
                                            std::string add = std::move(*picked);
                                            auto list = parse_excluded_folders(state.excluded_folders_u8.get());
                                            bool dup = false;
                                            for (const auto& existing : list) {
                                                if (_stricmp(existing.c_str(), add.c_str()) == 0) {
                                                    dup = true;
                                                    break;
                                                }
                                            }
                                            if (!dup) {
                                                list.push_back(std::move(add));
                                                save_excluded_folders(list);
                                                is_exclusions_expanded = true;
                                            }
                                        }
                                    },
                                .content = Text{.text = Loc::Tr("settings.folders.add", "Add Folder...")},
                            },
                            Button{
                                .variant = ButtonVariant::Neutral,
                                .padding = Symmetric{.horizontal = 12.0f, .vertical = 0.0f},
                                .height = 32.0f,
                                .enabled = ui::bind(state.excluded_folders_u8,
                                                    [](const std::string& s) { return !s.empty(); }),
                                .on_click = [save_excluded_folders] { save_excluded_folders({}); },
                                .content = Text{.text = Loc::Tr("settings.folders.clear_all", "Clear All")},
                            },
                        },
                },
            .content =
                VerticalStack{
                    .spacing = 0.0f,
                    .content =
                        {
                            Border{
                                .padding = Edges{.left = 52.0f, .top = 12.0f, .right = 16.0f, .bottom = 12.0f},
                                .min_height = 50.0f,
                                .visible =
                                    ui::bind(state.excluded_folders_u8, [](const std::string& s) { return s.empty(); }),
                                .content =
                                    Text{
                                        .text = Loc::Tr("settings.folders.empty", "No excluded folders added yet."),
                                        .role = TextRole::Body,
                                        .foreground = [](const Theme& t) { return t.colors().text_secondary; },
                                        .vertical_alignment = Alignment::Center,
                                    },
                            },
                            ForEach<std::string>{
                                .items = ui::bind(state.excluded_folders_u8, parse_excluded_folders),
                                .key = [](const std::string& p) { return p; },
                                .item = [&state, parse_excluded_folders,
                                         save_excluded_folders](const std::string& folder_path) -> Spec {
                                    std::filesystem::path fs_p(WideFromUtf8(folder_path));
                                    std::string title = Utf8FromWide(fs_p.filename().wstring());
                                    if (title.empty()) title = folder_path;
                                    return Border{
                                        .border_brush =
                                            [](const Theme& t) {
                                                return t.dark ? Color::from_rgba(0, 0, 0, 64)
                                                              : Color::from_rgba(0, 0, 0, 15);
                                            },
                                        .border_thickness = Edges{.bottom = 1.0f},
                                        .padding = Edges{.left = 52.0f, .top = 8.0f, .right = 16.0f, .bottom = 8.0f},
                                        .min_height = 56.0f,
                                        .content =
                                            HorizontalStack{
                                                .spacing = 12.0f,
                                                .child_alignment = Alignment::Center,
                                                .content =
                                                    {
                                                        Icon{
                                                            .source = IconGlyph{U'\uE8B7', "Segoe Fluent Icons", 18.0f},
                                                            .size = 18.0f,
                                                        },
                                                        VerticalStack{
                                                            .spacing = 2.0f,
                                                            .vertical_alignment = Alignment::Center,
                                                            .content =
                                                                {
                                                                    Text{
                                                                        .text = title,
                                                                        .role = TextRole::Body,
                                                                    },
                                                                    Text{
                                                                        .text = folder_path,
                                                                        .role = TextRole::Caption,
                                                                        .foreground =
                                                                            [](const Theme& t) {
                                                                                return t.colors().text_secondary;
                                                                            },
                                                                    },
                                                                },
                                                        },
                                                        Spacer{},
                                                        Button{
                                                            .variant = ButtonVariant::Subtle,
                                                            .padding = Symmetric{.horizontal = 8.0f, .vertical = 0.0f},
                                                            .height = 32.0f,
                                                            .tool_tip = Loc::Tr("settings.folders.remove_tooltip",
                                                                                "Remove excluded folder"),
                                                            .accessibility = {.name = Loc::Tr(
                                                                                  "settings.folders.remove_tooltip",
                                                                                  "Remove excluded folder")},
                                                            .on_click =
                                                                [folder_path, &state, parse_excluded_folders,
                                                                 save_excluded_folders] {
                                                                    auto list = parse_excluded_folders(
                                                                        state.excluded_folders_u8.get());
                                                                    std::erase_if(
                                                                        list, [&folder_path](const std::string& item) {
                                                                            return _stricmp(item.c_str(),
                                                                                            folder_path.c_str()) == 0;
                                                                        });
                                                                    save_excluded_folders(list);
                                                                },
                                                            .content =
                                                                Icon{
                                                                    .source = IconGlyph{U'\uE74D', "Segoe Fluent Icons",
                                                                                        14.0f},
                                                                    .size = 14.0f,
                                                                },
                                                        },
                                                    },
                                            },
                                    };
                                },
                            },
                        },
                },
        });

    // 1.5 Backup & Reset
    settings_sections.push_back(Text{
        .text = Loc::Tr("settings.backup.group", "Backup & Reset"),
        .role = TextRole::BodyStrong,
        .margin = Edges{.top = 24.0f, .bottom = 8.0f},
    });

    static Property<bool> is_backup_expanded{false};
    static Property<std::string> backup_location_u8{Utf8FromWide(
        NativeRegistryService::GetSettingString(L"BackupLocation", PlatformService::GetDefaultBackupDir()))};
    static Property<bool> backup_exists{false};
    static Property<std::string> backup_status_text{Loc::Tr("settings.backup.none", "No backup found")};
    static Property<std::string> backup_filename_text{Loc::Tr("settings.backup.none", "No backup found")};
    static Property<std::string> backup_machine_text{Loc::Tr("settings.backup.none", "No backup found")};
    static Property<std::string> backup_created_text{Loc::Tr("settings.backup.none", "No backup found")};

    auto refresh_backup_info = []() {
        BackupFileInfo info = PlatformService::InspectBackupFile(backup_location_u8.get());
        backup_exists = info.exists;
        backup_status_text = std::move(info.statusText);
        backup_filename_text = std::move(info.filenameText);
        backup_machine_text = std::move(info.machineText);
        backup_created_text = std::move(info.createdText);
    };
    refresh_backup_info();

    auto make_backup_info_row = [](const std::string& label, Binding<std::string> value, Spec trailing = {}) -> Spec {
        SpecList cols;
        cols.push_back(Text{
            .text = label,
            .role = TextRole::Body,
            .foreground = [](const Theme& t) { return t.colors().text_secondary; },
            .width = 130.0f,
            .vertical_alignment = Alignment::Center,
        });
        cols.push_back(Text{
            .text = std::move(value),
            .role = TextRole::Body,
            .foreground = [](const Theme& t) { return t.colors().text_secondary; },
            .vertical_alignment = Alignment::Center,
        });
        if (trailing) {
            cols.push_back(std::move(trailing));
        }
        return HorizontalStack{
            .spacing = 4.0f,
            .child_alignment = Alignment::Center,
            .content = std::move(cols),
        };
    };

    std::vector<SettingsExpanderItem> backup_items;
    backup_items.push_back(SettingsExpanderItem{
        .header = Loc::Tr("settings.backup.location", "Location"),
        .content =
            HorizontalStack{
                .spacing = 8.0f,
                .child_alignment = Alignment::Center,
                .content =
                    {
                        Text{
                            .text = backup_location_u8,
                            .role = TextRole::Body,
                            .foreground = [](const Theme& t) { return t.colors().text_secondary; },
                            .vertical_alignment = Alignment::Center,
                        },
                        Button{
                            .variant = ButtonVariant::Neutral,
                            .padding = Symmetric{.horizontal = 8.0f, .vertical = 0.0f},
                            .height = 32.0f,
                            .tool_tip = Loc::Tr("settings.backup.choose_tooltip", "Choose backup folder"),
                            .accessibility = {.name =
                                                  Loc::Tr("settings.backup.choose_tooltip", "Choose backup folder")},
                            .on_click =
                                [&state, refresh_backup_info] {
                                    HWND owner =
                                        state.window ? reinterpret_cast<HWND>(state.window->native_handle()) : nullptr;
                                    std::wstring pickTitle =
                                        Loc::TrW("settings.backup.pick_title", L"Select Backup Folder");
                                    if (auto picked = PlatformService::PickFolderUtf8(owner, pickTitle.c_str())) {
                                        NativeRegistryService::SetSettingString(L"BackupLocation",
                                                                                WideFromUtf8(*picked));
                                        backup_location_u8 = std::move(*picked);
                                        refresh_backup_info();
                                    }
                                },
                            .content =
                                Icon{
                                    .source = IconGlyph{U'\uED25', "Segoe Fluent Icons", 16.0f},
                                    .size = 16.0f,
                                },
                        },
                    },
            },
    });
    backup_items.push_back(SettingsExpanderItem{
        .header = "",
        .content =
            VerticalStack{
                .spacing = 4.0f,
                .margin = Edges{.top = 12.0f, .bottom = 12.0f},
                .content =
                    {
                        Text{
                            .text = Loc::Tr("settings.backup.info", "Backup information"),
                            .role = TextRole::Body,
                            .margin = Edges{.bottom = 4.0f},
                        },
                        make_backup_info_row(Loc::Tr("settings.backup.status", "Status:"), backup_status_text,
                                             Button{
                                                 .variant = ButtonVariant::Subtle,
                                                 .padding = Symmetric{.horizontal = 6.0f, .vertical = 0.0f},
                                                 .height = 24.0f,
                                                 .on_click = [refresh_backup_info] { refresh_backup_info(); },
                                                 .content =
                                                     Text{
                                                         .text = Loc::Tr("common.refresh", "Refresh"),
                                                         .role = TextRole::Body,
                                                         .foreground = [](const Theme& t) { return t.colors().accent; },
                                                     },
                                             }),
                        make_backup_info_row(Loc::Tr("settings.backup.filename", "File name:"), backup_filename_text),
                        make_backup_info_row(Loc::Tr("settings.backup.machine", "Source machine:"),
                                             backup_machine_text),
                        make_backup_info_row(Loc::Tr("settings.backup.created", "Created at:"), backup_created_text),
                    },
            },
    });

    settings_sections.push_back(SettingsExpander{
        .header = Loc::Tr("settings.section.backup", "Back up and restore your settings"),
        .description = Loc::Tr("settings.backup.desc", "ShellThumbs will apply restored settings automatically"),
        .icon = IconGlyph{U'\uE777', "Segoe Fluent Icons", 18.0f},
        .is_expanded = is_backup_expanded,
        .header_content =
            HorizontalStack{
                .spacing = 8.0f,
                .child_alignment = Alignment::Center,
                .content =
                    {
                        Button{
                            .variant = ButtonVariant::Neutral,
                            .padding = Symmetric{.horizontal = 14.0f, .vertical = 0.0f},
                            .height = 32.0f,
                            .on_click =
                                [&state, refresh_backup_info] {
                                    bool ok = PlatformService::ExportBackupToDir(backup_location_u8.get());
                                    refresh_backup_info();
                                    if (!ok && state.window) {
                                        state.window->show_modal(Dialog{
                                            .title = Loc::Tr("settings.backup.fail_title", "Backup Failed"),
                                            .close = {.text = Loc::Tr("common.ok", "OK")},
                                            .content =
                                                Text{
                                                    .text = Loc::Tr("settings.backup.fail_msg",
                                                                    "Failed to write settings backup to the "
                                                                    "selected location."),
                                                    .role = TextRole::Body,
                                                    .wrapping = TextWrapping::Wrap,
                                                },
                                        });
                                    }
                                },
                            .content = Text{.text = Loc::Tr("settings.backup.btn_backup", "Back up")},
                        },
                        Button{
                            .variant = ButtonVariant::Neutral,
                            .padding = Symmetric{.horizontal = 14.0f, .vertical = 0.0f},
                            .height = 32.0f,
                            .enabled = backup_exists,
                            .on_click =
                                [&state, refresh_backup_info] {
                                    bool ok = PlatformService::ImportBackupFromDir(backup_location_u8.get());
                                    if (ok) state.ReloadAllSettings();
                                    refresh_backup_info();
                                    if (state.window) {
                                        state.window->show_modal(Dialog{
                                            .title = ok ? Loc::Tr("settings.restore.ok_title", "Settings Restored")
                                                        : Loc::Tr("settings.restore.fail_title", "Restore Failed"),
                                            .close = {.text = Loc::Tr("common.ok", "OK")},
                                            .content =
                                                Text{
                                                    .text = ok ? Loc::Tr("settings.restore.ok_msg",
                                                                         "Your ShellThumbs settings have been "
                                                                         "restored and applied.")
                                                               : Loc::Tr("settings.restore.fail_msg",
                                                                         "No valid settings were found in the "
                                                                         "backup file."),
                                                    .role = TextRole::Body,
                                                    .wrapping = TextWrapping::Wrap,
                                                },
                                        });
                                    }
                                },
                            .content = Text{.text = Loc::Tr("settings.backup.btn_restore", "Restore")},
                        },
                    },
            },
        .items = std::move(backup_items),
    });

    settings_sections.push_back(SettingsCard{
        .header = Loc::Tr("settings.reset.header", "Reset All Settings"),
        .description =
            Loc::Tr("settings.reset.desc", "Restore theme, file size limits, and previewer options to their defaults"),
        .icon = IconGlyph{U'\uE777', "Segoe Fluent Icons", 18.0f},
        .content =
            Button{
                .variant = ButtonVariant::Neutral,
                .on_click =
                    [&state] {
                        if (!state.window) return;
                        state.window->show_modal(Dialog{
                            .title = Loc::Tr("settings.reset.dialog_title", "Reset Settings to Defaults?"),
                            .default_button = DialogDefaultButton::Close,
                            .primary = {.text = Loc::Tr("settings.reset.dialog_primary", "Reset")},
                            .close = {.text = Loc::Tr("common.cancel", "Cancel")},
                            .on_closed =
                                [&state](DialogResult res) {
                                    if (res == DialogResult::Primary) {
                                        NativeRegistryService::ResetAllSettings();
                                        state.ReloadAllSettings();
                                    }
                                },
                            .content =
                                Text{
                                    .text = Loc::Tr("settings.reset.dialog_body",
                                                    "This will reset all ShellThumbs preferences (theme, file "
                                                    "size limits, Markdown/Table/Code options) back to factory "
                                                    "defaults. Format registrations will not be changed."),
                                    .role = TextRole::Body,
                                    .wrapping = TextWrapping::Wrap,
                                },
                        });
                    },
                .content = Text{.text = Loc::Tr("settings.reset.btn", "Reset Defaults")},
            },
    });

    // 3. About
    settings_sections.push_back(Text{
        .text = Loc::Tr("settings.section.about", "About"),
        .role = TextRole::BodyStrong,
        .margin = Edges{.top = 24.0f, .bottom = 8.0f},
    });

    std::vector<SettingsExpanderItem> about_items;
    about_items.push_back(SettingsExpanderItem{
        .header = Loc::Tr("settings.about.github", "GitHub Repository"),
        .content =
            Icon{
                .source = IconGlyph{U'\uE8A7', "Segoe Fluent Icons", 14.0f},
                .size = 14.0f,
                .foreground = [](const Theme& t) { return t.colors().text_secondary; },
            },
        .on_click = [] { PlatformService::OpenExternalUrl(L"https://github.com/jishnu-kv/ShellThumbs"); },
    });
    about_items.push_back(SettingsExpanderItem{
        .header = Loc::Tr("settings.about.bug", "File a bug or report an issue"),
        .content =
            Icon{
                .source = IconGlyph{U'\uE8A7', "Segoe Fluent Icons", 14.0f},
                .size = 14.0f,
                .foreground = [](const Theme& t) { return t.colors().text_secondary; },
            },
        .on_click = [] { PlatformService::OpenExternalUrl(L"https://github.com/jishnu-kv/ShellThumbs/issues"); },
    });
    about_items.push_back(SettingsExpanderItem{
        .header = "",
        .content =
            VerticalStack{
                .spacing = 6.0f,
                .margin = Edges{.top = 12.0f, .bottom = 12.0f},
                .content =
                    {
                        Text{
                            .text = Loc::Tr("settings.about.deps", "Dependencies & references"),
                            .margin = Edges{.bottom = 4.0f},
                        },
                        Button{
                            .variant = ButtonVariant::Subtle,
                            .padding = Symmetric{.horizontal = 6.0f, .vertical = 2.0f},
                            .height = 32.0f,
                            .on_click =
                                [] { PlatformService::OpenExternalUrl(L"https://github.com/libwinui/libwinui"); },
                            .content =
                                Text{
                                    .text = Loc::Tr("settings.about.dep_libwinui",
                                                    "libwinui (Native C++23 Win32 Fluent UI)"),
                                    .foreground = [](const Theme& t) { return t.colors().accent; },
                                },
                        },
                        Button{
                            .variant = ButtonVariant::Subtle,
                            .padding = Symmetric{.horizontal = 6.0f, .vertical = 2.0f},
                            .height = 32.0f,
                            .on_click =
                                [] {
                                    PlatformService::OpenExternalUrl(
                                        L"https://learn.microsoft.com/en-us/windows/win32/direct2d/direct2d-portal");
                                },
                            .content =
                                Text{
                                    .text = Loc::Tr("settings.about.dep_win",
                                                    "Direct2D / Direct3D 11 / C++/WinRT (Windows SDK)"),
                                    .foreground = [](const Theme& t) { return t.colors().accent; },
                                },
                        },
                        Button{
                            .variant = ButtonVariant::Subtle,
                            .padding = Symmetric{.horizontal = 6.0f, .vertical = 2.0f},
                            .height = 32.0f,
                            .on_click = [] { PlatformService::OpenExternalUrl(L"https://github.com/meta/zstd"); },
                            .content =
                                Text{
                                    .text = Loc::Tr("settings.about.dep_zstd", "zstd (Zstandard Compression)"),
                                    .foreground = [](const Theme& t) { return t.colors().accent; },
                                },
                        },
                        Button{
                            .variant = ButtonVariant::Subtle,
                            .padding = Symmetric{.horizontal = 6.0f, .vertical = 2.0f},
                            .height = 32.0f,
                            .on_click = [] { PlatformService::OpenExternalUrl(L"https://github.com/syoyo/tinyexr"); },
                            .content =
                                Text{
                                    .text = Loc::Tr("settings.about.dep_img", "tinyexr & stb_image"),
                                    .foreground = [](const Theme& t) { return t.colors().accent; },
                                },
                        },
                    },
            },
    });
#ifdef SHELLTHUMBS_ENABLE_UPDATE_CHECK
    about_items.push_back(SettingsExpanderItem{
        .header = Loc::Tr("settings.update.auto_check", "Automatically Check for Updates"),
        .description = Loc::Tr("settings.update.auto_check_desc",
                               "Check GitHub Releases on startup and notify when a new version is available"),
        .content = FluentToggle(state.auto_check_updates,
                                [&state](bool on) {
                                    state.auto_check_updates = on;
                                    NativeRegistryService::SetSettingInt(L"AutoCheckUpdates", on ? 1 : 0);
                                }),
    });
    about_items.push_back(SettingsExpanderItem{
        .header = Loc::Tr("settings.about.check_updates", "Check for Updates (GitHub Releases)"),
        .content =
            HorizontalStack{
                .spacing = 8.0f,
                .child_alignment = Alignment::Center,
                .content =
                    {
                        Text{
                            .text = state.update_status_text,
                            .role = TextRole::Caption,
                            .foreground = [](const Theme& t) { return t.colors().text_secondary; },
                            .visible =
                                ui::bind(state.update_status_text, [](const std::string& s) { return !s.empty(); }),
                        },
                        Icon{
                            .source = IconGlyph{U'\uE895', "Segoe Fluent Icons", 14.0f},
                            .size = 14.0f,
                            .foreground = [](const Theme& t) { return t.colors().text_secondary; },
                        },
                    },
            },
        .on_click =
            [&state] {
                state.update_status_text = Loc::Tr("settings.update.checking", "Checking...");
                CheckGitHubUpdateDetailedAsync([&state](GitHubUpdateInfo info) {
                    auto* swPtr = state.window_ref->get();
                    if (!swPtr) return;
                    HWND hSw = reinterpret_cast<HWND>(swPtr->native_handle());
                    if (!hSw || !IsWindow(hSw)) return;
                    swPtr->post([&state, info = std::move(info)]() {
                        state.update_status_text = "";
                        auto* swInner = state.window_ref->get();
                        if (!swInner) return;
                        if (!info.success) {
                            std::string msg =
                                (info.httpStatus == 403 || info.httpStatus == 429)
                                    ? Loc::Fmt("settings.update.rate_limit",
                                               "GitHub API rate limit reached (HTTP {}). Please try again later.",
                                               info.httpStatus)
                                    : (info.httpStatus != 0
                                           ? Loc::Fmt("settings.update.http_err",
                                                      "GitHub returned HTTP {} while checking for updates.",
                                                      info.httpStatus)
                                           : Loc::Tr("settings.update.net_err",
                                                     "Could not reach GitHub Releases. Please check your "
                                                     "internet connection and try again."));
                            swInner->show_modal(Dialog{
                                .title = Loc::Tr("settings.update.fail_title", "Update Check Failed"),
                                .close = {.text = Loc::Tr("common.close", "Close")},
                                .content =
                                    Text{
                                        .text = msg,
                                        .role = TextRole::Body,
                                        .wrapping = TextWrapping::Wrap,
                                    },
                            });
                        } else if (info.updateAvailable) {
                            state.latest_update_info = info;
                            const bool canAutoUpdate = !info.downloadUrl.empty() && info.expectedSha256.size() == 64;
                            swInner->show_modal(Dialog{
                                .title = Loc::Tr("settings.update.avail_title", "Update Available"),
                                .default_button = DialogDefaultButton::Primary,
                                .primary = {.text = canAutoUpdate
                                                        ? Loc::Tr("settings.update.avail_update_now", "Update Now")
                                                        : Loc::Tr("settings.update.avail_primary", "Download Update")},
                                .close = {.text = Loc::Tr("settings.update.avail_close", "Later")},
                                .on_closed =
                                    [&state, info](DialogResult res) {
                                        if (res == DialogResult::Primary) {
                                            state.StartUpdateDownload(info);
                                        }
                                    },
                                .content =
                                    Text{
                                        .text = Loc::Fmt("settings.update.avail_body",
                                                         "A new version ({}) is available on GitHub! You "
                                                         "are currently running version {}.",
                                                         info.latestVersion, GetAppVersion()),
                                        .role = TextRole::Body,
                                        .wrapping = TextWrapping::Wrap,
                                    },
                            });
                        } else {
                            swInner->show_modal(Dialog{
                                .title = Loc::Tr("settings.update.latest_title", "You're Up to Date"),
                                .close = {.text = Loc::Tr("common.ok", "OK")},
                                .content =
                                    Text{
                                        .text = Loc::Fmt(
                                            "settings.update.latest_body",
                                            "ShellThumbs {} is the latest version (latest GitHub release: {}).",
                                            GetAppVersion(), info.latestVersion),
                                        .role = TextRole::Body,
                                        .wrapping = TextWrapping::Wrap,
                                    },
                            });
                        }
                    });
                });
            },
    });
    static Property<std::string> notes_status_text{""};
    about_items.push_back(SettingsExpanderItem{
        .header = Loc::Tr("settings.update.release_notes", "Release Notes (Last 10 Releases)"),
        .content =
            HorizontalStack{
                .spacing = 8.0f,
                .child_alignment = Alignment::Center,
                .content =
                    {
                        Text{
                            .text = notes_status_text,
                            .role = TextRole::Caption,
                            .foreground = [](const Theme& t) { return t.colors().text_secondary; },
                            .visible = ui::bind(notes_status_text, [](const std::string& s) { return !s.empty(); }),
                        },
                        Icon{
                            .source = IconGlyph{U'\uE8A5', "Segoe Fluent Icons", 14.0f},
                            .size = 14.0f,
                            .foreground = [](const Theme& t) { return t.colors().text_secondary; },
                        },
                    },
            },
        .on_click =
            [&state] {
                notes_status_text = Loc::Tr("settings.update.loading_notes", "Loading...");
                FetchGitHubReleaseNotesAsync(
                    10, [&state](bool ok, std::vector<GitHubReleaseNote> notes, DWORD httpStatus) {
                        auto* swPtr = state.window_ref->get();
                        if (!swPtr) return;
                        HWND hSw = reinterpret_cast<HWND>(swPtr->native_handle());
                        if (!hSw || !IsWindow(hSw)) return;
                        swPtr->post([&state, ok, notes = std::move(notes), httpStatus]() {
                            notes_status_text = "";
                            auto* swInner = state.window_ref->get();
                            if (!swInner) return;
                            if (!ok) {
                                std::string msg =
                                    (httpStatus != 0)
                                        ? Loc::Fmt("settings.update.http_err",
                                                   "GitHub returned HTTP {} while checking for updates.", httpStatus)
                                        : Loc::Tr("settings.update.net_err",
                                                  "Could not reach GitHub Releases. Please check your "
                                                  "internet connection and try again.");
                                swInner->show_modal(Dialog{
                                    .title = Loc::Tr("settings.update.fail_title", "Update Check Failed"),
                                    .close = {.text = Loc::Tr("common.close", "Close")},
                                    .content =
                                        Text{
                                            .text = msg,
                                            .role = TextRole::Body,
                                            .wrapping = TextWrapping::Wrap,
                                        },
                                });
                                return;
                            }

                            SpecList rows;
                            if (notes.empty()) {
                                rows.push_back(Text{
                                    .text = Loc::Tr("settings.update.notes_empty",
                                                    "No published releases found on GitHub yet."),
                                    .role = TextRole::Body,
                                    .wrapping = TextWrapping::Wrap,
                                });
                            } else {
                                for (const auto& n : notes) {
                                    rows.push_back(Border{
                                        .border_brush =
                                            [](const Theme& t) {
                                                return t.dark ? Color::from_rgba(255, 255, 255, 22)
                                                              : Color::from_rgba(0, 0, 0, 20);
                                            },
                                        .border_thickness = Edges{.bottom = 1.0f},
                                        .padding = Edges{.bottom = 10.0f},
                                        .margin = Edges{.bottom = 10.0f},
                                        .content =
                                            VerticalStack{
                                                .spacing = 4.0f,
                                                .content =
                                                    {
                                                        HorizontalStack{
                                                            .spacing = 8.0f,
                                                            .child_alignment = Alignment::Center,
                                                            .content =
                                                                {
                                                                    Text{
                                                                        .text = n.version,
                                                                        .role = TextRole::BodyStrong,
                                                                    },
                                                                    Text{
                                                                        .text = n.publishedDate,
                                                                        .role = TextRole::Caption,
                                                                        .foreground =
                                                                            [](const Theme& t) {
                                                                                return t.colors().text_secondary;
                                                                            },
                                                                    },
                                                                },
                                                        },
                                                        Text{
                                                            .text = n.body.empty() ? std::string("Release ") + n.version
                                                                                   : n.body,
                                                            .role = TextRole::Caption,
                                                            .wrapping = TextWrapping::Wrap,
                                                        },
                                                    },
                                            },
                                    });
                                }
                            }

                            swInner->show_modal(Dialog{
                                .title = Loc::Tr("settings.update.notes_title", "Recent Release Notes"),
                                .primary = {.text = Loc::Tr("settings.update.view_github", "View on GitHub")},
                                .close = {.text = Loc::Tr("common.close", "Close")},
                                .on_closed =
                                    [](DialogResult r) {
                                        if (r == DialogResult::Primary) {
                                            PlatformService::OpenExternalUrl(
                                                L"https://github.com/jishnu-kv/ShellThumbs/releases");
                                        }
                                    },
                                .content =
                                    Scroll{
                                        .max_height = 380.0f,
                                        .content =
                                            VerticalStack{
                                                .spacing = 0.0f,
                                                .content = std::move(rows),
                                            },
                                    },
                            });
                        });
                    });
            },
    });
#endif

    static Property<bool> is_about_expanded{false};
    settings_sections.push_back(SettingsExpander{
        .header = Loc::Tr("app.name", "ShellThumbs"),
        .description = Loc::Tr("settings.about.copyright", "\xC2\xA9 2026 ShellThumbs. All rights reserved."),
        .icon = AppState::GetAppIcon(),
        .icon_size = 24.0f,
        .is_expanded = is_about_expanded,
        .header_content = Text{.text = GetAppVersion(),
                               .role = TextRole::Body,
                               .foreground = [](const Theme& t) { return t.colors().text_secondary; }},
        .items = std::move(about_items),
    });

    return BuildSettingsPageShell(Loc::Tr("settings.title", "Settings"), std::move(settings_sections));
}

} // namespace ShellThumbs::App
