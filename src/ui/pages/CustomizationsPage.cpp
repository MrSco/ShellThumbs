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
#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "FluentControls.hpp"
#include "CustomizationsPage.hpp"
#include "Localization.hpp"

using namespace ui;

namespace ShellThumbs::App {

Spec BuildCustomizationsPage(AppState& state) {
    auto make_custom_combo_card = [&](const std::string& label, const std::string& description, char32_t glyph,
                                      const std::vector<std::string>& options, Property<int>& prop,
                                      const wchar_t* regKey, float comboWidth = 210.0f) -> SettingsCard {
        return SettingsCard{
            .header = label,
            .description = description,
            .icon = IconGlyph{glyph, "Segoe Fluent Icons", 18.0f},
            .content =
                ComboBox{
                    .items = options,
                    .selected_index =
                        ui::bind(prop, [](int m) -> std::optional<std::size_t> { return static_cast<std::size_t>(m); }),
                    .width = comboWidth,
                    .on_selection_changed =
                        [&prop, regKey](std::optional<std::size_t> idx) {
                            if (idx) {
                                prop = static_cast<int>(*idx);
                                NativeRegistryService::SetSettingInt(regKey, static_cast<int>(*idx));
                                NativeRegistryService::NotifySettingsChanged(false);
                            }
                        },
                },
        };
    };

    SpecList custom_sections;

    custom_sections.push_back(Text{
        .text = Loc::Tr("custom.section.svg", "Scalable Vector Graphics (SVG)"),
        .role = TextRole::BodyStrong,
        .margin = Edges{.top = 0.0f, .bottom = 8.0f},
    });
    custom_sections.push_back(make_custom_combo_card(
        Loc::Tr("custom.svg_mode.header", "SVG Background Mode"),
        Loc::Tr("custom.svg_mode.desc", "Specify background canvas fill for scalable vector graphics (.svg)"),
        U'\uE8B9',
        {Loc::Tr("custom.svg_mode.opt_solid", "Solid Color"),
         Loc::Tr("custom.svg_mode.opt_adaptive", "Adaptive (Theme)"),
         Loc::Tr("custom.svg_mode.opt_transparent", "Transparent")},
        state.svg_color_mode, L"SvgColorMode", 210.0f));
    auto svg_color_debounce = std::make_shared<ui::Subscription>();
    custom_sections
        .push_back(
            SettingsCard{
                .header = Loc::Tr("custom.svg_color.header", "SVG Background Color"),
                .description = Loc::Tr("custom.svg_color.desc",
                                       "Solid fill color applied when Background Mode is set to Solid Color"),
                .icon = IconGlyph{U'\uE790', "Segoe Fluent Icons", 18.0f},
                .content =
                    Flyout{
                        .placement = PopupPlacement::Below,
                        .anchor =
                            Button{
                                .variant = ButtonVariant::Subtle,
                                .padding = Symmetric{.horizontal = 8.0f, .vertical = 4.0f},
                                .height = 32.0f,
                                .vertical_alignment = Alignment::Center,
                                .accessibility = {.name = Loc::Tr("custom.svg_color.header", "SVG Background Color")},
                                .content =
                                    HorizontalStack{
                                        .spacing = 8.0f,
                                        .child_alignment = Alignment::Center,
                                        .vertical_alignment = Alignment::Center,
                                        .content =
                                            {
                                                Border{
                                                    .background = ui::bind(state.svg_color, [](Color c) { return c; }),
                                                    .border_brush = Color::from_rgba(0, 0, 0, 50),
                                                    .border_thickness = Thickness{1.0f},
                                                    .corner_radius = 4.0f,
                                                    .width = 44.0f,
                                                    .height = 22.0f,
                                                },
                                                Icon{.source = IconGlyph{U'\uE70D', "Segoe Fluent Icons", 10.0f}},
                                            },
                                    },
                            },
                        .content =
                            ColorPicker{
                                .color = state.svg_color,
                                .alpha_enabled = false,
                                .more_button_visible = false,
                                .hex_input_visible = true,
                                .on_color_changed =
                                    [&state, svg_color_debounce](Color c) {
                                        state.svg_color = c;
                                        uint8_t r8 =
                                            static_cast<uint8_t>(std::clamp(c.r * 255.0f + 0.5f, 0.0f, 255.0f));
                                        uint8_t g8 =
                                            static_cast<uint8_t>(std::clamp(c.g * 255.0f + 0.5f, 0.0f, 255.0f));
                                        uint8_t b8 =
                                            static_cast<uint8_t>(std::clamp(c.b * 255.0f + 0.5f, 0.0f, 255.0f));
                                        uint32_t rgb = (static_cast<uint32_t>(r8) << 16) |
                                                       (static_cast<uint32_t>(g8) << 8) | static_cast<uint32_t>(b8);
                                        if (state.window) {
                                            *svg_color_debounce =
                                                state.window->after(std::chrono::milliseconds(150), [rgb]() {
                                                    NativeRegistryService::SetSettingInt(L"SvgColor",
                                                                                         static_cast<int>(rgb));
                                                    NativeRegistryService::NotifySettingsChanged(false);
                                                });
                                        } else {
                                            NativeRegistryService::SetSettingInt(L"SvgColor", static_cast<int>(rgb));
                                            NativeRegistryService::NotifySettingsChanged(false);
                                        }
                                    },
                            },
                    },
                .visible = ui::bind(state.svg_color_mode, [](int m) { return m == 0; }),
            });

    custom_sections.push_back(Text{
        .text = Loc::Tr("custom.section.docs", "Documents & Markdown"),
        .role = TextRole::BodyStrong,
        .margin = Edges{.top = 20.0f, .bottom = 8.0f},
    });
    custom_sections.push_back(make_custom_combo_card(
        Loc::Tr("custom.md_font.header", "Markdown Base Font Size"),
        Loc::Tr("custom.md_font.desc", "Base typography scale used for document paragraphs and code blocks"), U'\uE8D2',
        {Loc::Tr("custom.md_font.opt_small", "Small (13px)"),
         Loc::Tr("custom.md_font.opt_medium", "Medium (14px - Default)"),
         Loc::Tr("custom.md_font.opt_large", "Large (16px)")},
        state.markdown_font_size, L"MarkdownFontSize", 210.0f));
    custom_sections.push_back(SettingsCard{
        .header = Loc::Tr("custom.md_github.header", "Load GitHub Assets"),
        .description = Loc::Tr("custom.md_github.desc", "Download and render remote GitHub-hosted media assets (e.g. "
                                                        "github.com/user-attachments/assets) in Markdown previews"),
        .icon = IconGlyph{U'\uE753', "Segoe Fluent Icons", 18.0f},
        .content = FluentToggle(state.markdown_load_github_assets,
                                [&state](bool on) {
                                    state.markdown_load_github_assets = on;
                                    NativeRegistryService::SetSettingInt(L"MarkdownLoadGithubAssets", on ? 1 : 0);
                                    NativeRegistryService::NotifySettingsChanged(false);
                                }),
    });
    custom_sections.push_back(SettingsCard{
        .header = Loc::Tr("custom.md_video.header", "Inline Video Player"),
        .description = Loc::Tr("custom.md_video.desc",
                               "Enable interactive Media Foundation video playback for embedded <video> blocks "
                               "in Markdown previews"),
        .icon = IconGlyph{U'\uE714', "Segoe Fluent Icons", 18.0f},
        .content =
            HorizontalStack{
                .spacing = 12.0f,
                .child_alignment = Alignment::Center,
                .content =
                    {
                        Border{
                            .background =
                                [](const Theme& t) {
                                    return t.dark ? Color::from_rgba(255, 185, 0, 32)
                                                  : Color::from_rgba(217, 119, 6, 22);
                                },
                            .border_brush =
                                [](const Theme& t) {
                                    return t.dark ? Color::from_rgba(255, 185, 0, 90)
                                                  : Color::from_rgba(217, 119, 6, 80);
                                },
                            .border_thickness = Thickness{1.0f},
                            .corner_radius = 10.0f,
                            .padding = Symmetric{.horizontal = 8.0f, .vertical = 2.0f},
                            .content =
                                Text{
                                    .text = Loc::Tr("custom.badge.experimental", "Experimental"),
                                    .role = TextRole::Caption,
                                    .foreground =
                                        [](const Theme& t) {
                                            return t.dark ? Color::from_rgb(255, 208, 72) : Color::from_rgb(161, 82, 0);
                                        },
                                },
                        },
                        FluentToggle(state.markdown_video_player,
                                     [&state](bool on) {
                                         state.markdown_video_player = on;
                                         NativeRegistryService::SetSettingInt(L"MarkdownVideoPlayer", on ? 1 : 0);
                                         NativeRegistryService::NotifySettingsChanged(false);
                                     }),
                    },
            },
    });

    custom_sections.push_back(Text{
        .text = Loc::Tr("custom.section.tables", "Spreadsheets & Tabular Data"),
        .role = TextRole::BodyStrong,
        .margin = Edges{.top = 20.0f, .bottom = 8.0f},
    });
    custom_sections.push_back(make_custom_combo_card(
        Loc::Tr("custom.table_theme.header", "Table Grid Theme"),
        Loc::Tr("custom.table_theme.desc", "Row styling and alternating shading for CSV and TSV spreadsheets"),
        U'\uF0E3',
        {Loc::Tr("custom.table_theme.opt_zebra", "Zebra Alternating"),
         Loc::Tr("custom.table_theme.opt_minimal", "Clean Minimal")},
        state.table_theme, L"TableTheme", 210.0f));
    custom_sections.push_back(make_custom_combo_card(
        Loc::Tr("custom.table_rows.header", "Maximum Preview Rows"),
        Loc::Tr("custom.table_rows.desc", "Maximum number of rows loaded and rendered in the interactive preview grid"),
        U'\uF0E3',
        {Loc::Tr("custom.table_rows.opt_100", "100 rows"), Loc::Tr("custom.table_rows.opt_500", "500 rows (Default)"),
         Loc::Tr("custom.table_rows.opt_1000", "1,000 rows"), Loc::Tr("custom.table_rows.opt_5000", "5,000 rows")},
        state.table_max_rows, L"TableMaxRows", 210.0f));

    custom_sections.push_back(Text{
        .text = Loc::Tr("custom.section.code", "Developer Source Code & Scripts"),
        .role = TextRole::BodyStrong,
        .margin = Edges{.top = 20.0f, .bottom = 8.0f},
    });
    custom_sections.push_back(make_custom_combo_card(
        Loc::Tr("custom.code_wrap.header", "Code Word Wrap"),
        Loc::Tr("custom.code_wrap.desc", "Wrapping behavior for developer source code and plain text preview lines"),
        U'\uE8E4',
        {Loc::Tr("custom.code_wrap.opt_off", "Off"), Loc::Tr("custom.code_wrap.opt_on", "On (Default)"),
         Loc::Tr("custom.code_wrap.opt_word", "Word Boundary")},
        state.code_word_wrap, L"CodeWordWrap", 210.0f));
    custom_sections.push_back(make_custom_combo_card(
        Loc::Tr("custom.code_lines.header", "Show Line Numbers"),
        Loc::Tr("custom.code_lines.desc", "Display line numbering gutter on the left edge of code preview pane"),
        U'\uE8FD',
        {Loc::Tr("custom.code_lines.opt_show", "Show Line Numbers"),
         Loc::Tr("custom.code_lines.opt_hide", "Hide Line Numbers")},
        state.code_line_numbers, L"CodeLineNumbers", 210.0f));
    custom_sections.push_back(make_custom_combo_card(
        Loc::Tr("custom.code_font.header", "Editor Font Family"),
        Loc::Tr("custom.code_font.desc", "Monospace typeface family used for code syntax rendering"), U'\uE8D2',
        {Loc::Tr("custom.code_font.opt_cascadia", "Cascadia Code / Consolas"),
         Loc::Tr("custom.code_font.opt_fira", "Fira Code"), Loc::Tr("custom.code_font.opt_segoe", "Segoe UI Variable")},
        state.code_font_family, L"CodeFontFamily", 210.0f));

    custom_sections.push_back(MakeRestartExplorerInfoBar(
        Loc::Tr("custom.infobar.restart_msg",
                "Changes to customization settings require restarting Windows File Explorer to take effect."),
        [] { NativeRegistryService::RestartExplorer(); }));

    return BuildSettingsPageShell(Loc::Tr("custom.title", "Customizations"), std::move(custom_sections));
}

} // namespace ShellThumbs::App
