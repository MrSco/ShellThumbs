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
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "FluentControls.hpp"
#include "FormatsPage.hpp"
#include "FormatMeta.hpp"
#include "Localization.hpp"
#include "PlatformService.hpp"
#include "Utf8.hpp"

using namespace ui;

namespace ShellThumbs::App {

Spec BuildFormatsPage(AppState& state) {
    auto search_box = AutoSuggestBox{
        .placeholder_text =
            Loc::Tr("formats.search_placeholder", "Search formats (.svg, .obj, .dwg, .csv, 3D, CAD...)"),
        .width = 300.0f,
        .horizontal_alignment = Alignment::Leading,
        .vertical_alignment = Alignment::Center,
        .on_text_changed = [&state](const AutoSuggestBoxTextChangedArgs& args) { state.UpdateSearchText(args.text); },
        .on_query_submitted =
            [&state](const AutoSuggestBoxQuerySubmittedArgs& args) { state.UpdateSearchText(args.query_text); },
        .control = state.search_box_ctl,
    };

    auto install_all_button = Button{
        .variant = ButtonVariant::Accent,
        .padding = Symmetric{.horizontal = 14.0f, .vertical = 0.0f},
        .height = 32.0f,
        .vertical_alignment = Alignment::Center,
        .tool_tip = Loc::Tr("formats.install_all_tooltip", "Register all thumbnail providers and preview handlers"),
        .on_click =
            [&state] {
                NativeRegistryService::InstallAllFormats(state.formats);
                for (std::size_t i = 0; i < state.formats.size(); ++i) {
                    *state.format_toggles[i] = AppState::FormatModeFromState(state.formats[i]);
                }
                state.code_general_master = true;
                state.code_shell_master = true;
                state.code_config_master = true;
                state.code_master = true;
                state.code_files_enabled = true;
                state.RecountActive();
                state.UpdateMasterToggles();
                state.RefreshConflicts();
            },
        .content = Text{.text = Loc::Tr("formats.install_all", "Install All")},
    };

    auto uninstall_all_button = Button{
        .variant = ButtonVariant::Neutral,
        .padding = Symmetric{.horizontal = 14.0f, .vertical = 0.0f},
        .height = 32.0f,
        .vertical_alignment = Alignment::Center,
        .tool_tip = Loc::Tr("formats.uninstall_all_tooltip", "Unregister all handlers from Windows File Explorer"),
        .enabled = ui::bind([](int count, bool code_on) { return count > 0 || code_on; }, state.total_active,
                            state.code_files_enabled),
        .on_click =
            [&state] {
                NativeRegistryService::UninstallAllFormats(state.formats);
                for (auto& t : state.format_toggles)
                    *t = 0;
                state.code_general_master = false;
                state.code_shell_master = false;
                state.code_config_master = false;
                state.code_master = false;
                state.code_files_enabled = false;
                state.total_active = 0;
                state.UpdateMasterToggles();
                state.RefreshConflicts();
            },
        .content = Text{.text = Loc::Tr("formats.uninstall_all", "Uninstall All")},
    };

    auto more_menu = MenuFlyout{
        .items =
            {
                MenuItem{.text = Loc::Tr("formats.menu.purge_cache", "Purge Cache"),
                         .icon = IconGlyph{U'\uE74D', "Segoe Fluent Icons", 14.0f},
                         .on_click = [&state] { state.ShowPurgeCacheDialog(*state.window); }},
                MenuItem{.text = Loc::Tr("formats.menu.scan_conflicts", "Scan Conflicts"),
                         .icon = IconGlyph{U'\uE721', "Segoe Fluent Icons", 14.0f},
                         .on_click = [&state] { state.ShowConflictScanDialog(*state.window); }},
                MenuItem::separator(),
                MenuItem{.text = Loc::Tr("formats.menu.restart_explorer", "Restart Explorer"),
                         .icon = IconGlyph{U'\uE72C', "Segoe Fluent Icons", 14.0f},
                         .on_click = [] { NativeRegistryService::RestartExplorer(); }},
            },
        .anchor =
            Button{
                .variant = ButtonVariant::Neutral,
                .width = 34.0f,
                .height = 32.0f,
                .vertical_alignment = Alignment::Center,
                .tool_tip = Loc::Tr("formats.actions_tooltip", "Explorer Actions"),
                .accessibility = {.name = Loc::Tr("formats.actions_tooltip", "Explorer Actions")},
                .content = Icon{.source = IconGlyph{U'\uE712', "Segoe Fluent Icons", 13.0f}},
            },
    };

    auto status_text = Text{
        .text = ui::bind(
            [&state](int active, bool code_on, int conf) {
                std::string codeState =
                    code_on ? Loc::Tr("common.enabled", "enabled") : Loc::Tr("common.disabled", "disabled");
                std::string s =
                    Loc::Fmt("formats.status.summary", "{} / {} formats active  \xE2\x80\xA2  {} code extensions {}",
                             active, state.formats.size(), std::size(ShellThumbs::s_codeExtensions), codeState);
                if (conf > 0) {
                    s += conf == 1 ? Loc::Fmt("formats.status.conflict_singular", "  \xE2\x80\xA2  {} conflict", conf)
                                   : Loc::Fmt("formats.status.conflict_plural", "  \xE2\x80\xA2  {} conflicts", conf);
                }
                return s;
            },
            state.total_active, state.code_files_enabled, state.conflicts_count),
        .role = TextRole::Caption,
        .foreground = [](const Theme& t) { return t.colors().text_secondary; },
    };

    auto header_row = Grid{
        .columns = {GridLength::fraction(1.0f), GridLength::auto_()},
        .column_spacing = 16.0f,
        .margin = Edges{.left = 36.0f, .top = 36.0f, .right = 36.0f, .bottom = 12.0f},
        .max_width = 1200.0f,
        .horizontal_alignment = Alignment::Stretch,
        .content =
            {
                Cell{
                    .column = 0,
                    .content =
                        VerticalStack{
                            .spacing = 4.0f,
                            .content =
                                {
                                    Text{
                                        .text = Loc::Tr("formats.title", "Formats"),
                                        .role = TextRole::Title,
                                    },
                                    std::move(status_text),
                                },
                        },
                },
                Cell{
                    .column = 1,
                    .content =
                        HorizontalStack{
                            .spacing = 8.0f,
                            .child_alignment = Alignment::Center,
                            .vertical_alignment = Alignment::Center,
                            .content =
                                {
                                    std::move(install_all_button),
                                    std::move(uninstall_all_button),
                                    std::move(more_menu),
                                },
                        },
                },
            },
    };

    std::vector<std::string> filter_items = {
        Loc::Tr("formats.filter.all", "All"),
        Loc::Tr("formats.filter.active", "Active"),
        Loc::Tr("formats.filter.inactive", "Inactive"),
        Loc::Tr("formats.filter.vectors", "Vectors"),
        Loc::Tr("formats.filter.3d_cad", "3D & CAD"),
        Loc::Tr("formats.filter.media_raw", "Media & RAW"),
        Loc::Tr("formats.filter.docs_code", "Docs & Code"),
    };

    auto search_filter_row = Grid{
        .columns = {GridLength::fraction(1.0f), GridLength::auto_()},
        .column_spacing = 12.0f,
        .margin = Edges{.left = 36.0f, .top = 4.0f, .right = 36.0f, .bottom = 12.0f},
        .max_width = 1200.0f,
        .horizontal_alignment = Alignment::Stretch,
        .content =
            {
                Cell{.column = 0, .content = std::move(search_box)},
                Cell{
                    .column = 1,
                    .content =
                        HorizontalStack{
                            .spacing = 0.0f,
                            .vertical_alignment = Alignment::Center,
                            .content =
                                {
                                    Segmented{
                                        .items = filter_items,
                                        .selected_index = state.active_filter_chip,
                                        .on_selection_changed =
                                            [&state](std::size_t idx) { state.active_filter_chip = idx; },
                                        .visible = ui::bind(state.window_width, [](float w) { return w >= 986.0f; }),
                                    },
                                    ComboBox{
                                        .items = filter_items,
                                        .selected_index = ui::bind(
                                            state.active_filter_chip,
                                            [](std::size_t idx) -> std::optional<std::size_t> { return idx; }),
                                        .width = 160.0f,
                                        .visible = ui::bind(state.window_width, [](float w) { return w < 986.0f; }),
                                        .on_selection_changed =
                                            [&state](std::optional<std::size_t> idx) {
                                                if (idx) state.active_filter_chip = *idx;
                                            },
                                    },
                                },
                        },
                },
            },
    };

    auto conflict_infobar = InfoBar{
        .title =
            ui::bind(state.conflicts_count,
                     [](int count) {
                         return count == 1
                                    ? Loc::Fmt("formats.conflict.title_singular", "{} Handler Conflict Detected", count)
                                    : Loc::Fmt("formats.conflict.title_plural", "{} Handler Conflicts Detected", count);
                     }),
        .message = ui::bind(state.conflicts_count,
                            [&state](int count) {
                                if (count == 0) {
                                    return std::string("");
                                }
                                std::string summary =
                                    Loc::Tr("formats.conflict.overridden_prefix", "Overridden by external providers: ");
                                std::size_t limit = std::min(state.detected_conflicts.size(), std::size_t{4});
                                for (std::size_t i = 0; i < limit; ++i) {
                                    if (i > 0) summary += ", ";
                                    summary += Utf8FromWide(state.detected_conflicts[i].extension) + " (" +
                                               Utf8FromWide(state.detected_conflicts[i].handlerLabel) + ")";
                                }
                                if (state.detected_conflicts.size() > limit) {
                                    summary += Loc::Fmt("formats.conflict.and_more", " and {} more",
                                                        state.detected_conflicts.size() - limit);
                                }
                                return summary;
                            }),
        .is_open = true,
        .severity = InfoBarSeverity::Warning,
        .closable = false,
        .margin = Edges{.top = 8.0f, .bottom = 12.0f},
        .horizontal_alignment = Alignment::Stretch,
        .visible = ui::bind(state.conflicts_count, [](int count) { return count > 0; }),
        .action_button_content =
            Button{
                .variant = ButtonVariant::Neutral,
                .on_click = [&state] { state.ShowConflictScanDialog(*state.window); },
                .content = Text{.text = Loc::Tr("formats.conflict.view_resolve", "View & Resolve")},
            },
    };

    auto raw_ext_tip = std::make_shared<Control<TeachingTip>>();
    auto infobar_stack = VerticalStack{
        .spacing = 0.0f,
        .margin = Edges{.left = 36.0f, .right = 36.0f},
        .max_width = 1200.0f,
        .horizontal_alignment = Alignment::Stretch,
        .content =
            {
                std::move(conflict_infobar),
                TeachingTip{
                    .title = Loc::Tr("formats.raw.codec_tip_title", "Microsoft Raw Image Extension"),
                    .subtitle = Loc::Tr(
                        "formats.raw.codec_tip_subtitle",
                        "Most RAW formats render natively via embedded previews. Raw-sensor-only files such as .crw, "
                        ".mrw, and 16-bit .dcr require the Microsoft Raw Image Extension from the Microsoft Store."),
                    .icon = IconGlyph{U'\uE722', "Segoe Fluent Icons", 20.0f},
                    .action_button_text = Loc::Tr("formats.raw.codec_tip_action", "Get from Microsoft Store"),
                    .light_dismiss = false,
                    .placement = PopupPlacement::Below,
                    .max_width = 420.0f,
                    .on_action_button_click =
                        [raw_ext_tip]() {
                            PlatformService::OpenExternalUrl(L"ms-windows-store://pdp/?productid=9nctdw2w1bh8");
                            if (*raw_ext_tip) (*raw_ext_tip)->set_open(false);
                        },
                    .control = *raw_ext_tip,
                },
            },
    };

    std::vector<bool> format_rendered(state.formats.size(), false);

    struct VisibilityTrack {
        std::string keywords;
        std::size_t category_chip;
        Property<bool>* master_prop;
    };
    std::vector<VisibilityTrack> vis_tracks;

    // Helper to generate search + filter-chip visibility binding for an expander
    auto make_group_visibility = [&](const std::string& keywords, std::size_t category_chip,
                                     Property<bool>& master_prop) {
        std::string kw = StringToLower(keywords);
        vis_tracks.push_back(VisibilityTrack{kw, category_chip, &master_prop});
        return ui::bind(
            [kw = std::move(kw), category_chip](const std::string& raw_q, std::size_t chip, bool is_active) {
                if (chip == 1 && !is_active) return false;
                if (chip == 2 && is_active) return false;
                if (chip >= 3 && chip != category_chip) return false;
                if (raw_q.empty()) return true;
                return kw.find(StringToLower(raw_q)) != std::string::npos;
            },
            state.search_text, state.active_filter_chip, master_prop);
    };

    // Helper to generate search visibility binding for a group of keywords
    auto make_search_visibility = [&](const std::string& keywords) {
        std::string kw = StringToLower(keywords);
        vis_tracks.push_back(VisibilityTrack{kw, 0, nullptr});
        return ui::bind(
            [kw = std::move(kw)](const std::string& raw_q) {
                if (raw_q.empty()) return true;
                return kw.find(StringToLower(raw_q)) != std::string::npos;
            },
            state.search_text);
    };

    // Helper to create handler mode ComboBox for a format (Off, Thumbnails & Preview, Thumbnails Only, Preview Only)
    auto make_format_toggle = [&](int fmt_idx) {
        auto& mode_prop = *state.format_toggles[fmt_idx];
        const auto& f = state.formats[fmt_idx];
        std::vector<std::string> opts;
        if (f.supportsThumbnail && f.supportsPreview) {
            opts = {Loc::Tr("formats.mode.off", "Off"), Loc::Tr("formats.mode.both", "Thumbnails & Preview"),
                    Loc::Tr("formats.mode.thumb_only", "Thumbnails Only"),
                    Loc::Tr("formats.mode.preview_only", "Preview Only")};
        } else if (f.supportsThumbnail) {
            opts = {Loc::Tr("formats.mode.off", "Off"), Loc::Tr("formats.mode.thumb_only", "Thumbnails Only")};
        } else {
            opts = {Loc::Tr("formats.mode.off", "Off"), Loc::Tr("formats.mode.preview_only", "Preview Only")};
        }
        return ComboBox{
            .items = std::move(opts),
            .selected_index =
                ui::bind(mode_prop, [](int m) -> std::optional<std::size_t> { return static_cast<std::size_t>(m); }),
            .width = 180.0f,
            .on_selection_changed =
                [&state, fmt_idx, &mode_prop](std::optional<std::size_t> sel) {
                    if (!sel) return;
                    int mode = static_cast<int>(*sel);
                    mode_prop = mode;
                    auto& fmt = state.formats[fmt_idx];
                    bool wantThumb = false;
                    bool wantPrev = false;
                    if (fmt.supportsThumbnail && fmt.supportsPreview) {
                        wantThumb = (mode == 1 || mode == 2);
                        wantPrev = (mode == 1 || mode == 3);
                    } else if (mode == 1) {
                        wantThumb = fmt.supportsThumbnail;
                        wantPrev = fmt.supportsPreview;
                    }
                    NativeRegistryService::SetFormatHandlers(fmt, wantThumb, wantPrev, true);
                    NativeRegistryService::NotifyShell();
                    state.RecountActive();
                    state.UpdateMasterToggles();
                    state.RefreshConflicts();
                },
        };
    };

    // -------------------------------------------------------------------------
    // 3. Per-Format Toggle & Category Expander Builders
    // -------------------------------------------------------------------------
    auto make_raw_codec_info_button = [raw_ext_tip]() {
        auto info_btn = std::make_shared<Control<Button>>();
        return Button{
            .variant = ButtonVariant::Subtle,
            .padding = Symmetric{.horizontal = 8.0f, .vertical = 0.0f},
            .height = 30.0f,
            .vertical_alignment = Alignment::Center,
            .tool_tip = Loc::Tr("formats.raw.codec_tip_tooltip", "About Microsoft Raw Image Extension"),
            .accessibility = {.name = "Microsoft Raw Image Extension info"},
            .on_click =
                [raw_ext_tip, info_btn]() {
                    if (*raw_ext_tip && *info_btn) {
                        (*raw_ext_tip)->set_target(*info_btn);
                        (*raw_ext_tip)->set_open(true);
                    }
                },
            .control = *info_btn,
            .content = Icon{.source = IconGlyph{U'\uE946', "Segoe Fluent Icons", 14.0f}},
        };
    };

    // Helper to build per-format toggle rows inside a SettingsExpander
    auto make_format_expander_items = [&](const std::vector<int>& indices) -> std::vector<SettingsExpanderItem> {
        std::vector<SettingsExpanderItem> items;
        items.reserve(indices.size());
        for (int idx : indices) {
            if (idx < 0 || idx >= static_cast<int>(state.formats.size())) continue;
            const auto& f = state.formats[idx];
            const FormatMeta meta = GetFormatMeta(f.extension, f.displayName);
            const std::string ext_u8 = Utf8FromWide(f.extension);
            const std::string kw = StringToLower(meta.displayName + " " + ext_u8 + " " + meta.description);
            bool needs_wic_raw_tip =
                (_wcsicmp(f.extension.c_str(), L".crw") == 0 || _wcsicmp(f.extension.c_str(), L".mrw") == 0 ||
                 _wcsicmp(f.extension.c_str(), L".dcr") == 0);
            Spec item_content = needs_wic_raw_tip
                                    ? Spec{HorizontalStack{
                                          .spacing = 8.0f,
                                          .vertical_alignment = Alignment::Center,
                                          .content = {make_raw_codec_info_button(), make_format_toggle(idx)},
                                      }}
                                    : Spec{make_format_toggle(idx)};
            items.push_back(SettingsExpanderItem{
                .header = std::format("{}  ({})", meta.displayName, ext_u8),
                .content = std::move(item_content),
                .visible = ui::bind(state.search_text,
                                    [kw](const std::string& raw_q) {
                                        if (raw_q.empty()) return true;
                                        return kw.find(StringToLower(raw_q)) != std::string::npos;
                                    }),
            });
        }
        return items;
    };

    // Helper to create group master toggle in expander header
    auto make_group_master_toggle = [&](Property<bool>& master_prop, const std::vector<int>& indices) {
        return FluentToggle(master_prop, [&state, &master_prop, indices](bool is_on) {
            master_prop = is_on;
            const std::wstring targetDll = is_on ? NativeRegistryService::GetTargetDllPath() : L"";
            for (int idx : indices) {
                if (idx >= 0 && idx < static_cast<int>(state.formats.size())) {
                    NativeRegistryService::SetFormatEnabled(state.formats[idx], is_on, true, targetDll);
                    *state.format_toggles[idx] = AppState::FormatModeFromState(state.formats[idx]);
                }
            }
            NativeRegistryService::NotifyShell();
            state.RecountActive();
            state.RefreshConflicts();
        });
    };

    // 5. Main Content: ALL Expanders on Top, followed by individual cards
    SpecList card_list;

    auto make_group_desc = [](const std::vector<int>& indices, std::string_view highlights) -> std::string {
        return Loc::Fmt("formats.group.desc_many", "{}  \xE2\x80\xA2  {} formats", highlights, indices.size());
    };

    // =========================================================================
    // EXPANDER 1: Scalable Vector Graphics (.svg)
    // =========================================================================
    {
        for (int idx : state.svg_indices) {
            if (idx >= 0 && idx < static_cast<int>(state.formats.size())) format_rendered[idx] = true;
        }

        card_list.push_back(SettingsExpander{
            .header = Loc::Tr("formats.group.svg.header", "Scalable Vector Graphics (SVG)"),
            .description = ".svg",
            .icon = IconGlyph{U'\uE8B9', "Segoe Fluent Icons", 18.0f},
            .is_expanded = state.is_svg_expanded,
            .header_content = make_group_master_toggle(state.svg_master, state.svg_indices),
            .items = make_format_expander_items(state.svg_indices),
            .visible = make_group_visibility("svg scalable vector graphics web xml", 3, state.svg_master),
        });
    }

    // =========================================================================
    // EXPANDER 2: Design, Vectors & Publishing (.ai, .eps, .psd, .psb, .indd, .idml, .cdr)
    // =========================================================================
    {
        for (int idx : state.vector_indices) {
            if (idx >= 0 && idx < static_cast<int>(state.formats.size())) format_rendered[idx] = true;
        }

        card_list.push_back(SettingsExpander{
            .header = Loc::Tr("formats.group.vector.header", "Design, Vectors & Publishing"),
            .description = make_group_desc(state.vector_indices, ".ai, .eps, .psd, .indd, .cdr, .fig, .sketch"),
            .icon = IconGlyph{U'\uE790', "Segoe Fluent Icons", 18.0f},
            .is_expanded = state.is_vector_expanded,
            .header_content = make_group_master_toggle(state.vector_master, state.vector_indices),
            .items = make_format_expander_items(state.vector_indices),
            .visible = make_group_visibility(
                "design vector graphic publishing ai eps psd psb indd idml cdr afdesign afphoto afpub clip pdn sketch "
                "fig xd adobe illustrator photoshop indesign coreldraw affinity clipstudio paint.net figma",
                3, state.vector_master),
        });
    }

    // =========================================================================
    // EXPANDER 3: 3D Models & Digital Assets (.obj, .fbx, .glb, .gltf, .stl, etc.)
    // =========================================================================
    {
        for (int idx : state.mesh_indices) {
            if (idx >= 0 && idx < static_cast<int>(state.formats.size())) format_rendered[idx] = true;
        }

        card_list.push_back(SettingsExpander{
            .header = Loc::Tr("formats.group.mesh3d.header", "3D Models & Digital Assets"),
            .description = make_group_desc(state.mesh_indices, ".obj, .fbx, .glb, .gltf, .stl, .blend"),
            .icon = IconGlyph{U'\uF158', "Segoe Fluent Icons", 18.0f},
            .is_expanded = state.is_mesh3d_expanded,
            .header_content = make_group_master_toggle(state.mesh_master, state.mesh_indices),
            .items = make_format_expander_items(state.mesh_indices),
            .visible = make_group_visibility("3d model mesh obj fbx glb gltf stl ply 3ds dae c4d 3dm skp max blend "
                                             "usdz usd amf flt ms3d lxf tilt sbsar autodesk blender substance lego",
                                             4, state.mesh_master),
        });
    }

    // =========================================================================
    // EXPANDER 4: CAD & Engineering Assemblies (.dwg, .dxf, .step, .stp, etc.)
    // =========================================================================
    {
        for (int idx : state.cad_indices) {
            if (idx >= 0 && idx < static_cast<int>(state.formats.size())) format_rendered[idx] = true;
        }

        card_list.push_back(SettingsExpander{
            .header = Loc::Tr("formats.group.cad.header", "CAD & Engineering Assemblies"),
            .description = make_group_desc(state.cad_indices, ".dwg, .dxf, .step, .iges, .sldprt, .ipt, .rvt"),
            .icon = IconGlyph{U'\uE81E', "Segoe Fluent Icons", 18.0f},
            .is_expanded = state.is_cad_expanded,
            .header_content = make_group_master_toggle(state.cad_master, state.cad_indices),
            .items = make_format_expander_items(state.cad_indices),
            .visible =
                make_group_visibility("cad architecture dwg dwt dxf dwf step stp iges igs sldprt sldasm slddrw sldlfp "
                                      "solidworks ipt iam idw ipn inventor f3d fusion fusion360 fcstd freecad par psm "
                                      "asm dft solid edge catpart catproduct catdrawing catia rvt rfa rte rft revit",
                                      4, state.cad_master),
        });
    }

    // =========================================================================
    // EXPANDER 5: CNC, CAM & Toolpaths (.gcode, .bgcode, .nc, .tap, .gco, .ngc, .art, .rlf)
    // =========================================================================
    {
        for (int idx : state.cnc_indices) {
            if (idx >= 0 && idx < static_cast<int>(state.formats.size())) format_rendered[idx] = true;
        }

        card_list.push_back(SettingsExpander{
            .header = Loc::Tr("formats.group.cnc.header", "CNC, CAM & 3D Printing"),
            .description = make_group_desc(state.cnc_indices, ".gcode, .bgcode, .nc, .ctb, .goo, .lbrn, .crv"),
            .icon = IconGlyph{U'\uEB3C', "Segoe Fluent Icons", 18.0f},
            .is_expanded = state.is_cnc_expanded,
            .header_content = make_group_master_toggle(state.cnc_master, state.cnc_indices),
            .items = make_format_expander_items(state.cnc_indices),
            .visible = make_group_visibility(
                "cnc toolpath gcode bgcode nc tap gco ngc ufp sl1 sl1s makerbot ctb cbddlp photon pwmx pwma "
                "pws goo lbrn lbrn2 crv crv3d prusa mach3 chitubox anycubic elegoo lightburn vectric",
                4, state.cnc_master),
        });
    }

    // =========================================================================
    // EXPANDER 6: Raster Images & Textures (.cur, .hdr, .exr, .kra, .apng, .png, etc.)
    // =========================================================================
    {
        for (int idx : state.media_indices) {
            if (idx >= 0 && idx < static_cast<int>(state.formats.size())) format_rendered[idx] = true;
        }

        card_list.push_back(SettingsExpander{
            .header = Loc::Tr("formats.group.media.header", "Raster Images, Textures & Media"),
            .description = make_group_desc(state.media_indices, ".cur, .hdr, .exr, .kra, .apng, .heic, .xcf"),
            .icon = IconGlyph{U'\uEA69', "Segoe Fluent Icons", 18.0f},
            .is_expanded = state.is_media_expanded,
            .header_content = make_group_master_toggle(state.media_master, state.media_indices),
            .items = make_format_expander_items(state.media_indices),
            .visible = make_group_visibility(
                "media image cur cursor pointer hdr exr radiance openexr kra krita ora openraster apng png gif "
                "animation qoi tga dds texture picture wbmp pcx heic heif xcf gimp procreate wfp filmora",
                5, state.media_master),
        });
    }

    // =========================================================================
    // EXPANDER 7: Camera RAW Photography (.cr2, .cr3, .nef, .arw, .dng, etc.)
    // =========================================================================
    {
        for (int idx : state.raw_indices) {
            if (idx >= 0 && idx < static_cast<int>(state.formats.size())) format_rendered[idx] = true;
        }

        card_list.push_back(SettingsExpander{
            .header = Loc::Tr("formats.group.raw.header", "Camera RAW Photography"),
            .description = make_group_desc(state.raw_indices, ".cr2, .cr3, .nef, .arw, .dng, .orf, .raf"),
            .icon = IconGlyph{U'\uE722', "Segoe Fluent Icons", 18.0f},
            .is_expanded = state.is_raw_expanded,
            .header_content = make_group_master_toggle(state.raw_master, state.raw_indices),
            .items = make_format_expander_items(state.raw_indices),
            .visible =
                make_group_visibility("camera raw canon nikon sony adobe cr2 cr3 crw nef nrw arw sr2 srf dng orf rw2 "
                                      "pef raf srw 3fr fff iiq x3f mrw kdc dcr erf mef mos rwl gpr photo dslr "
                                      "hasselblad samsung minolta kodak mamiya leaf leica gopro sigma",
                                      5, state.raw_master),
        });
    }

    // =========================================================================
    // EXPANDER 8: Documents, Books & Markdown (.pdf, .epub, .cbz, .md, etc.)
    // =========================================================================
    {
        for (int idx : state.doc_indices) {
            if (idx >= 0 && idx < static_cast<int>(state.formats.size())) format_rendered[idx] = true;
        }

        card_list.push_back(SettingsExpander{
            .header = Loc::Tr("formats.group.doc.header", "Documents, Office, Books & Markdown"),
            .description = make_group_desc(state.doc_indices, ".pdf, .docx, .xlsx, .pptx, .epub, .cbz, .md"),
            .icon = IconGlyph{U'\uE7C3', "Segoe Fluent Icons", 18.0f},
            .is_expanded = state.is_doc_expanded,
            .header_content = make_group_master_toggle(state.doc_master, state.doc_indices),
            .items = make_format_expander_items(state.doc_indices),
            .visible = make_group_visibility(
                "document documents office books publications pdf docx xlsx pptx ppt dotx xltx potx vsdx vsdm visio "
                "word excel powerpoint odt ods odp odg ott ots otp otg opendocument xps oxps xmind epub cbz comic "
                "markdown md mdown mkd mkdn mdwn mdtxt mdtext rmd pages numbers key doc readme",
                6, state.doc_master),
        });
    }

    // =========================================================================
    // EXPANDER 9: Spreadsheets & Tabular Data (.csv, .tsv)
    // =========================================================================
    {
        for (int idx : state.table_indices) {
            if (idx >= 0 && idx < static_cast<int>(state.formats.size())) format_rendered[idx] = true;
        }

        card_list.push_back(SettingsExpander{
            .header = Loc::Tr("formats.group.table.header", "Spreadsheets & Tabular Data"),
            .description = ".csv, .tsv",
            .icon = IconGlyph{U'\uF0E3', "Segoe Fluent Icons", 18.0f},
            .is_expanded = state.is_table_expanded,
            .header_content = make_group_master_toggle(state.table_master, state.table_indices),
            .items = make_format_expander_items(state.table_indices),
            .visible = make_group_visibility(
                "spreadsheet spreadsheets table tabular data csv tsv excel comma tab separated values sheet grid", 6,
                state.table_master),
        });
    }

    // =========================================================================
    // EXPANDER 10: Typography & Fonts (.ttf, .otf)
    // =========================================================================
    {
        for (int idx : state.font_indices) {
            if (idx >= 0 && idx < static_cast<int>(state.formats.size())) format_rendered[idx] = true;
        }

        card_list.push_back(SettingsExpander{
            .header = Loc::Tr("formats.group.font.header", "Typography & Fonts"),
            .description = ".ttf, .otf",
            .icon = IconGlyph{U'\uE8D2', "Segoe Fluent Icons", 18.0f},
            .is_expanded = state.is_font_expanded,
            .header_content = make_group_master_toggle(state.font_master, state.font_indices),
            .items = make_format_expander_items(state.font_indices),
            .visible = make_group_visibility("font typography ttf otf truetype opentype", 6, state.font_master),
        });
    }

    // =========================================================================
    // EXPANDER 11: Developer Source Code & Shell Scripts
    // =========================================================================
    {
        auto code_visibility = make_group_visibility(
            "source code files monaco txt cpp c h py js ts json xml html css rs go java cs sql yaml yml ini toml "
            "config terminal shell script bat cmd ps1 sh bash zsh powershell command batch",
            6, state.code_master);

        // Subgroup helper for code expander (controls all 636 extensions partitioned into 3 groups)
        auto make_code_subgroup_row = [&](const std::string& label, Property<bool>& sub_prop,
                                          ShellThumbs::CodeGroup group) -> SettingsExpanderItem {
            auto toggle_ctl = FluentToggle(sub_prop, [&state, &sub_prop, group](bool is_on) {
                sub_prop = is_on;
                NativeRegistryService::SetCodeGroupEnabled(group, is_on);
                NativeRegistryService::NotifyShell();
                const bool any_on = (state.code_general_master.get() || state.code_shell_master.get() ||
                                     state.code_config_master.get());
                state.code_master = any_on;
                state.code_files_enabled = any_on;
            });

            return SettingsExpanderItem{
                .header = label,
                .content = std::move(toggle_ctl),
            };
        };

        std::vector<SettingsExpanderItem> code_subgroup_items;
        code_subgroup_items.push_back(make_code_subgroup_row(
            Loc::Fmt("formats.group.code.programming",
                     "Programming Languages — {} extensions (.cs, .cpp, .c, .h, .py, .js, .ts, .rs, .go, ...)",
                     ShellThumbs::GetCodeGroupCount(ShellThumbs::CodeGroup::Programming)),
            state.code_general_master, ShellThumbs::CodeGroup::Programming));
        code_subgroup_items.push_back(make_code_subgroup_row(
            Loc::Fmt("formats.group.code.shell",
                     "Command & Shell Scripts — {} extensions (.bat, .cmd, .ps1, .sh, .bash, .zsh, ...)",
                     ShellThumbs::GetCodeGroupCount(ShellThumbs::CodeGroup::ShellScripts)),
            state.code_shell_master, ShellThumbs::CodeGroup::ShellScripts));
        code_subgroup_items.push_back(make_code_subgroup_row(
            Loc::Fmt("formats.group.code.config",
                     "Configuration & Data — {} extensions (.json, .xml, .yaml, .yml, .ini, .toml, .sql, ...)",
                     ShellThumbs::GetCodeGroupCount(ShellThumbs::CodeGroup::ConfigData)),
            state.code_config_master, ShellThumbs::CodeGroup::ConfigData));

        auto code_master_toggle = FluentToggle(state.code_master, [&state](bool is_on) {
            state.code_master = is_on;
            state.code_general_master = is_on;
            state.code_shell_master = is_on;
            state.code_config_master = is_on;
            state.code_files_enabled = is_on;
            NativeRegistryService::SetCodeFormatsEnabled(is_on);
            NativeRegistryService::NotifyShell();
        });

        card_list.push_back(SettingsExpander{
            .header = Loc::Tr("formats.group.code.header", "Developer Source Code & Shell Scripts"),
            .description =
                Loc::Fmt("formats.group.code.desc",
                         "{} programming languages & scripts (.bat, .ps1, .sh, .cs, .cpp, .py, .js, .ts, .json, ...)",
                         std::size(ShellThumbs::s_codeExtensions)),
            .icon = IconGlyph{U'\uE943', "Segoe Fluent Icons", 18.0f},
            .is_expanded = state.is_code_expanded,
            .header_content = std::move(code_master_toggle),
            .items = std::move(code_subgroup_items),
            .visible = code_visibility,
        });
    }

    // =========================================================================
    // INDIVIDUAL FORMAT CARDS (any remaining standalone state.formats)
    // =========================================================================
    auto render_individual_card = [&](int fmt_idx) {
        if (fmt_idx < 0 || fmt_idx >= static_cast<int>(state.formats.size())) return;
        if (format_rendered[fmt_idx]) return;
        format_rendered[fmt_idx] = true;

        auto& f = state.formats[fmt_idx];
        const FormatMeta meta = GetFormatMeta(f.extension, f.displayName);
        const std::string name = meta.displayName;
        const std::string desc = meta.description;
        const std::string ext_u8 = Utf8FromWide(f.extension);
        card_list.push_back(SettingsCard{
            .header = name,
            .description = desc,
            .icon = meta.icon,
            .content = make_format_toggle(fmt_idx),
            .visible = make_search_visibility(name + " " + desc + " " + ext_u8),
        });
    };

    // Render any remaining standalone state.formats
    for (std::size_t i = 0; i < state.formats.size(); ++i) {
        if (!format_rendered[i]) {
            render_individual_card(static_cast<int>(i));
        }
    }

    auto vis_tracks_ptr = std::make_shared<std::vector<VisibilityTrack>>(std::move(vis_tracks));

    card_list.push_back(VerticalStack{
        .spacing = 10.0f,
        .child_alignment = Alignment::Center,
        .margin = Edges{.top = 64.0f, .bottom = 64.0f},
        .visible = ui::bind(
            [vis_tracks_ptr](const std::string& raw_q, std::size_t chip) {
                const std::string q = StringToLower(raw_q);
                for (const auto& vt : *vis_tracks_ptr) {
                    if (vt.master_prop) {
                        if (chip == 1 && !vt.master_prop->get()) continue;
                        if (chip == 2 && vt.master_prop->get()) continue;
                        if (chip >= 3 && chip != vt.category_chip) continue;
                    } else {
                        if (chip != 0) continue;
                    }
                    if (q.empty() || vt.keywords.find(q) != std::string::npos) {
                        return false;
                    }
                }
                return true;
            },
            state.search_text, state.active_filter_chip),
        .content =
            {
                Icon{
                    .source = IconGlyph{U'\uE721', "Segoe Fluent Icons", 36.0f},
                    .foreground = [](const Theme& t) { return t.colors().text_secondary; },
                },
                Text{
                    .text = Loc::Tr("formats.empty.title", "No matching formats found"),
                    .role = TextRole::Subtitle,
                },
                Text{
                    .text = Loc::Tr("formats.empty.subtitle",
                                    "Try a different extension, keyword, or clear the active filter."),
                    .role = TextRole::Body,
                    .foreground = [](const Theme& t) { return t.colors().text_secondary; },
                },
                Button{
                    .variant = ButtonVariant::Neutral,
                    .margin = Edges{.top = 6.0f},
                    .on_click =
                        [&state] {
                            state.UpdateSearchText("");
                            state.active_filter_chip = 0;
                        },
                    .content = Text{.text = Loc::Tr("formats.empty.clear", "Clear Search & Filters")},
                },
            },
    });

    // Assemble Main Scroll Container (full width so scrollbar sits on the right edge; content capped at 1200)
    auto main_scroll = Scroll{
        .content =
            VerticalStack{
                .spacing = 0.0f,
                .children_transitions = ui::bind(
                    [](const std::string& q, std::size_t chip) -> TransitionList {
                        if (q.empty() && chip == 0) return {};
                        return {AddRemoveTransition{}};
                    },
                    state.search_text, state.active_filter_chip),
                .margin = Edges{.left = 36.0f, .top = 0.0f, .right = 36.0f, .bottom = 36.0f},
                .max_width = 1200.0f,
                .horizontal_alignment = Alignment::Stretch,
                .content = std::move(card_list),
            },
    };

    auto main_layout = Grid{
        .columns = {GridLength::fraction(1.0f)},
        .rows = {GridLength::auto_(), GridLength::auto_(), GridLength::auto_(), GridLength::fraction(1.0f)},
        .horizontal_alignment = Alignment::Stretch,
        .content =
            {
                Cell{.row = 0, .content = std::move(header_row)},
                Cell{.row = 1, .content = std::move(search_filter_row)},
                Cell{.row = 2, .content = std::move(infobar_stack)},
                Cell{.row = 3, .content = std::move(main_scroll)},
            },
    };

    return main_layout;
}

} // namespace ShellThumbs::App
