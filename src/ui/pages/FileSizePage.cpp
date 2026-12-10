// SPDX-License-Identifier: MIT
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <winui/winui.hpp>
#include <optional>
#include <string>
#include <vector>

#include "FluentControls.hpp"
#include "FileSizePage.hpp"
#include "Localization.hpp"

using namespace ui;

namespace ShellThumbs::App {

Spec BuildFileSizePage(AppState& state) {
    SpecList fs_sections;

    auto make_fs_card = [&](const std::string& label, const std::string& description, char32_t glyph,
                            Property<int>& prop, const wchar_t* regName, std::vector<std::string> opts) {
        return SettingsCard{
            .header = label,
            .description = description,
            .icon = IconGlyph{glyph, "Segoe Fluent Icons", 18.0f},
            .content =
                ComboBox{
                    .items = std::move(opts),
                    .selected_index =
                        ui::bind(prop, [](int v) -> std::optional<size_t> { return static_cast<size_t>(v); }),
                    .min_width = 160.0f,
                    .on_selection_changed =
                        [&prop, regName](std::optional<size_t> idx) {
                            if (!idx) return;
                            prop = static_cast<int>(*idx);
                            NativeRegistryService::SetSettingInt(regName, static_cast<int>(*idx));
                            NativeRegistryService::NotifySettingsChanged();
                        },
                },
        };
    };

    const std::string optNoLimit = Loc::Tr("filesize.no_limit", "No limit");
    const std::string opt1 = Loc::Tr("filesize.opt_1mb", "1 MB");
    const std::string opt5Def = Loc::Tr("filesize.opt_5mb_default", "5 MB (Default)");
    const std::string opt10 = Loc::Tr("filesize.opt_10mb", "10 MB");
    const std::string opt25 = Loc::Tr("filesize.opt_25mb", "25 MB");
    const std::string opt25Def = Loc::Tr("filesize.opt_25mb_default", "25 MB (Default)");
    const std::string opt50 = Loc::Tr("filesize.opt_50mb", "50 MB");
    const std::string opt50Def = Loc::Tr("filesize.opt_50mb_default", "50 MB (Default)");
    const std::string opt100 = Loc::Tr("filesize.opt_100mb", "100 MB");
    const std::string opt100Def = Loc::Tr("filesize.opt_100mb_default", "100 MB (Default)");
    const std::string opt250 = Loc::Tr("filesize.opt_250mb", "250 MB");
    const std::string opt250Def = Loc::Tr("filesize.opt_250mb_default", "250 MB (Default)");
    const std::string opt500 = Loc::Tr("filesize.opt_500mb", "500 MB");

    fs_sections.push_back(make_fs_card(
        Loc::Tr("filesize.svg.header", "SVG"), Loc::Tr("filesize.svg.desc", "Skip .svg files larger than this limit"),
        U'\uE8B9', state.svg_max_size, L"SvgMaxFileSizeMB", {optNoLimit, opt10, opt25, opt50Def, opt100}));
    fs_sections.push_back(make_fs_card(Loc::Tr("filesize.doc.header", "Documents"),
                                       Loc::Tr("filesize.doc.desc", "Skip document files larger than this limit"),
                                       U'\uE7C3', state.doc_max_size, L"DocMaxFileSizeMB",
                                       {optNoLimit, opt25, opt50, opt100Def, opt250}));
    fs_sections.push_back(make_fs_card(
        Loc::Tr("filesize.design.header", "Design & Vector"),
        Loc::Tr("filesize.design.desc", "Skip .psd, .ai, .eps, .kra, .xcf larger than this limit"), U'\uE790',
        state.design_max_size, L"DesignMaxFileSizeMB", {optNoLimit, opt50, opt100, opt250Def, opt500}));
    fs_sections.push_back(make_fs_card(Loc::Tr("filesize.model3d.header", "3D & CAD"),
                                       Loc::Tr("filesize.model3d.desc", "Skip 3D and CAD files larger than this limit"),
                                       U'\uF158', state.model3d_max_size, L"Model3DMaxFileSizeMB",
                                       {optNoLimit, opt50, opt100, opt250Def, opt500}));
    fs_sections.push_back(make_fs_card(
        Loc::Tr("filesize.cad.header", "CAD Assemblies"),
        Loc::Tr("filesize.cad.desc", "Skip .step, .iges, .dwg, .dxf files larger than this limit"), U'\uE81E',
        state.cad_max_size, L"CadMaxFileSizeMB", {optNoLimit, opt50, opt100, opt250Def, opt500}));
    fs_sections.push_back(make_fs_card(
        Loc::Tr("filesize.cnc.header", "CNC & 3D Print"),
        Loc::Tr("filesize.cnc.desc", "Skip .gcode, .ctb, .goo, .lbrn files larger than this limit"), U'\uEB3C',
        state.cnc_max_size, L"CncMaxFileSizeMB", {optNoLimit, opt25, opt50, opt100Def, opt250}));
    fs_sections.push_back(make_fs_card(
        Loc::Tr("filesize.media.header", "Media & Animation"),
        Loc::Tr("filesize.media.desc", "Skip .gif, .apng, .heic, .tga files larger than this limit"), U'\uEA69',
        state.media_max_size, L"MediaMaxFileSizeMB", {optNoLimit, opt25, opt50, opt100Def, opt250}));
    fs_sections.push_back(
        make_fs_card(Loc::Tr("filesize.raw.header", "Camera RAW"),
                     Loc::Tr("filesize.raw.desc", "Skip RAW photography files larger than this limit"), U'\uE722',
                     state.raw_max_size, L"RawMaxFileSizeMB", {optNoLimit, opt50, opt100, opt250Def, opt500}));
    fs_sections.push_back(make_fs_card(
        Loc::Tr("filesize.table.header", "Tabular Data"),
        Loc::Tr("filesize.table.desc", "Skip previews for .csv and .tsv files larger than this limit"), U'\uF0E3',
        state.table_max_size, L"TableMaxFileSizeMB", {optNoLimit, opt10, opt25, opt50Def, opt100}));
    fs_sections.push_back(
        make_fs_card(Loc::Tr("filesize.font.header", "Fonts"),
                     Loc::Tr("filesize.font.desc", "Skip .ttf and .otf font files larger than this limit"), U'\uE8D2',
                     state.font_max_size, L"FontMaxFileSizeMB", {optNoLimit, opt10, opt25Def, opt50, opt100}));
    fs_sections.push_back(
        make_fs_card(Loc::Tr("filesize.code.header", "Source Code"),
                     Loc::Tr("filesize.code.desc",
                             "Skip syntax-highlighted previews for code & script files larger than this limit"),
                     U'\uE943', state.code_max_size, L"CodeMaxFileSizeMB", {optNoLimit, opt1, opt5Def, opt10, opt25}));

    fs_sections.push_back(MakeRestartExplorerInfoBar(
        Loc::Tr("filesize.infobar.restart_msg",
                "Changes to file size limits require restarting Windows File Explorer to take effect."),
        [] { NativeRegistryService::RestartExplorer(); }));

    return BuildSettingsPageShell(Loc::Tr("filesize.title", "File Size Limits"), std::move(fs_sections));
}

} // namespace ShellThumbs::App
