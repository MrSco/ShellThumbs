// SPDX-License-Identifier: MIT
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <winui/winui.hpp>
#include <chrono>
#include <commdlg.h>
#include <filesystem>
#include <memory>
#include <optional>
#include <shlobj.h>
#include <shlwapi.h>
#include <thumbcache.h>
#include <string>
#include <vector>

#include "FluentControls.hpp"
#include "DiagnosticsPage.hpp"
#include "Localization.hpp"
#include "PlatformService.hpp"
#include "Utf8.hpp"

using namespace ui;

namespace ShellThumbs::App {

namespace {
void LoadDiagnosticsLog(AppState& state) {
    auto res = PlatformService::ReadDiagnosticsLog();
    state.diag_log_has_entries = res.hasEntries;
    state.diag_log_text = std::move(res.text);
}

void RefreshDiagConflicts(AppState& state) {
    state.RefreshConflicts();
    if (state.detected_conflicts.empty()) {
        state.diag_conflicts_summary =
            Loc::Tr("diag.conflicts.none_summary", "No third-party Thumbnail or Preview handler conflicts detected.");
    } else {
        std::string s =
            Loc::Fmt("diag.conflicts.count_summary", "{} conflict(s) detected:\n", state.detected_conflicts.size());
        std::size_t limit = (std::min)(state.detected_conflicts.size(), std::size_t{25});
        for (std::size_t i = 0; i < limit; ++i) {
            const auto& c = state.detected_conflicts[i];
            s += std::format("  - {} [{}]: {} ({})\n", Utf8FromWide(c.extension), Utf8FromWide(c.sourceKey),
                             Utf8FromWide(c.handlerLabel), Utf8FromWide(c.conflictingClsid));
        }
        if (state.detected_conflicts.size() > limit) {
            s += Loc::Fmt("diag.conflicts.more", "  ... and {} more.\n", state.detected_conflicts.size() - limit);
        }
        state.diag_conflicts_summary = s;
    }
}

Bitmap HBitmapToUiBitmap(HBITMAP hBmp) {
    if (!hBmp) return {};
    BITMAP bm{};
    if (GetObjectW(hBmp, sizeof(bm), &bm) == 0 || bm.bmWidth <= 0 || bm.bmHeight == 0) return {};
    int w = bm.bmWidth;
    int h = (bm.bmHeight > 0) ? bm.bmHeight : -bm.bmHeight;
    Bitmap out(w, h, PixelFormat::Bgra8Premultiplied);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    HDC hdc = GetDC(nullptr);
    int rows = GetDIBits(hdc, hBmp, 0, static_cast<UINT>(h), out.bytes().data(), &bi, DIB_RGB_COLORS);
    ReleaseDC(nullptr, hdc);
    return (rows > 0) ? out : Bitmap{};
}
} // namespace

void RunDiagnosticsFileTest(AppState& state, const std::wstring& path) {
    if (path.empty()) return;
    state.tester_file_path = Utf8FromWide(path);
    std::filesystem::path fp(path);
    std::wstring ext = fp.extension().wstring();
    const FormatDescriptor* desc = ext.empty() ? nullptr : FormatRegistry::FindByExtension(ext.c_str());

    if (!desc) {
        state.tester_thumb_source = Bitmap{};
        state.tester_result_summary = Loc::Fmt("diag.tester.not_registered",
                                               "Extension '{}' is not registered in ShellThumbs.", Utf8FromWide(ext));
        return;
    }

    std::string regStatus = Loc::Tr("diag.tester.unregistered", "Unregistered");
    const std::string onStr = Loc::Tr("common.on", "On");
    const std::string offStr = Loc::Tr("common.off", "Off");
    for (const auto& f : state.formats) {
        if (_wcsicmp(f.extension.c_str(), ext.c_str()) == 0) {
            regStatus = Loc::Fmt("diag.tester.reg_status", "Thumb: {} | Preview: {}",
                                 f.thumbnailEnabled ? onStr : offStr, f.previewEnabled ? onStr : offStr);
            break;
        }
    }

    std::wstring dllPath = NativeRegistryService::GetTargetDllPath();
    HMODULE hDll = LoadLibraryW(dllPath.c_str());
    if (!hDll) {
        state.tester_thumb_source = Bitmap{};
        state.tester_result_summary =
            Loc::Fmt("diag.tester.dll_load_failed", "Failed to load ShellThumbs.dll (err={}).", GetLastError());
        return;
    }

    using DllGetClassObjFn = HRESULT(STDAPICALLTYPE*)(REFCLSID, REFIID, void**);
    auto pGetClassObj = reinterpret_cast<DllGetClassObjFn>(GetProcAddress(hDll, "DllGetClassObject"));
    if (!pGetClassObj) {
        FreeLibrary(hDll);
        state.tester_thumb_source = Bitmap{};
        state.tester_result_summary =
            Loc::Tr("diag.tester.export_missing", "DllGetClassObject export missing from ShellThumbs.dll.");
        return;
    }

    std::string thumbInfo = Loc::Tr("diag.tester.not_supported", "Not supported");
    Bitmap renderedBmp;
    if (desc->clsidThumbnail != CLSID_NULL) {
        auto t0 = std::chrono::steady_clock::now();
        IClassFactory* factory = nullptr;
        HRESULT hr = pGetClassObj(desc->clsidThumbnail, IID_PPV_ARGS(&factory));
        if (SUCCEEDED(hr) && factory) {
            IThumbnailProvider* tp = nullptr;
            hr = factory->CreateInstance(nullptr, IID_PPV_ARGS(&tp));
            if (SUCCEEDED(hr) && tp) {
                IInitializeWithFile* iwf = nullptr;
                IInitializeWithStream* iws = nullptr;
                if (SUCCEEDED(tp->QueryInterface(IID_PPV_ARGS(&iwf))) && iwf) {
                    hr = iwf->Initialize(path.c_str(), STGM_READ);
                    iwf->Release();
                } else if (SUCCEEDED(tp->QueryInterface(IID_PPV_ARGS(&iws))) && iws) {
                    IStream* stm = nullptr;
                    hr =
                        SHCreateStreamOnFileEx(path.c_str(), STGM_READ | STGM_SHARE_DENY_NONE, 0, FALSE, nullptr, &stm);
                    if (SUCCEEDED(hr) && stm) {
                        hr = iws->Initialize(stm, STGM_READ);
                        stm->Release();
                    }
                    iws->Release();
                }
                if (SUCCEEDED(hr)) {
                    HBITMAP hBmp = nullptr;
                    WTS_ALPHATYPE alpha = WTSAT_ARGB;
                    hr = tp->GetThumbnail(256, &hBmp, &alpha);
                    if (SUCCEEDED(hr) && hBmp) {
                        renderedBmp = HBitmapToUiBitmap(hBmp);
                        DeleteObject(hBmp);
                    }
                }
                tp->Release();
            }
            factory->Release();
        }
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
        if (SUCCEEDED(hr) && !renderedBmp.empty()) {
            thumbInfo =
                Loc::Fmt("diag.tester.ok_thumb", "OK ({}x{}, {} ms)", renderedBmp.width(), renderedBmp.height(), ms);
        } else {
            thumbInfo = Loc::Fmt("diag.tester.failed", "Failed (0x{:08X}, {} ms)", static_cast<unsigned>(hr), ms);
        }
    }

    std::string prevInfo = Loc::Tr("diag.tester.not_supported", "Not supported");
    if (desc->clsidPreview != CLSID_NULL) {
        auto t0 = std::chrono::steady_clock::now();
        IClassFactory* factory = nullptr;
        HRESULT hr = pGetClassObj(desc->clsidPreview, IID_PPV_ARGS(&factory));
        if (SUCCEEDED(hr) && factory) {
            IPreviewHandler* ph = nullptr;
            hr = factory->CreateInstance(nullptr, IID_PPV_ARGS(&ph));
            if (SUCCEEDED(hr) && ph) {
                IInitializeWithFile* iwf = nullptr;
                IInitializeWithStream* iws = nullptr;
                if (desc->preferFilePath && SUCCEEDED(ph->QueryInterface(IID_PPV_ARGS(&iwf))) && iwf) {
                    hr = iwf->Initialize(path.c_str(), STGM_READ);
                    iwf->Release();
                } else if (SUCCEEDED(ph->QueryInterface(IID_PPV_ARGS(&iws))) && iws) {
                    IStream* stm = nullptr;
                    hr =
                        SHCreateStreamOnFileEx(path.c_str(), STGM_READ | STGM_SHARE_DENY_NONE, 0, FALSE, nullptr, &stm);
                    if (SUCCEEDED(hr) && stm) {
                        hr = iws->Initialize(stm, STGM_READ);
                        stm->Release();
                    }
                    iws->Release();
                } else if (SUCCEEDED(ph->QueryInterface(IID_PPV_ARGS(&iwf))) && iwf) {
                    hr = iwf->Initialize(path.c_str(), STGM_READ);
                    iwf->Release();
                }
                if (SUCCEEDED(hr)) {
                    HWND hostHwnd = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 320, 240, nullptr, nullptr,
                                                    GetModuleHandleW(nullptr), nullptr);
                    if (hostHwnd) {
                        RECT rc{0, 0, 320, 240};
                        ph->SetWindow(hostHwnd, &rc);
                        hr = ph->DoPreview();
                        ph->Unload();
                        DestroyWindow(hostHwnd);
                    } else {
                        hr = HRESULT_FROM_WIN32(GetLastError());
                    }
                }
                ph->Release();
            }
            factory->Release();
        }
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
        prevInfo = SUCCEEDED(hr)
                       ? Loc::Fmt("diag.tester.ok_ms", "OK ({} ms)", ms)
                       : Loc::Fmt("diag.tester.failed", "Failed (0x{:08X}, {} ms)", static_cast<unsigned>(hr), ms);
    }

    FreeLibrary(hDll);
    state.tester_thumb_source = std::move(renderedBmp);
    state.tester_result_summary =
        Loc::Fmt("diag.tester.summary", "Format: {} ({})\nHKCU Status: {}\nThumbnail: {}\nPreview: {}",
                 Utf8FromWide(desc->displayName), Utf8FromWide(desc->extension), regStatus, thumbInfo, prevInfo);
    LoadDiagnosticsLog(state);
}

Spec BuildDiagnosticsPage(AppState& state) {
    auto load_diagnostics_log = [&state]() { LoadDiagnosticsLog(state); };
    auto refresh_diag_conflicts = [&state]() { RefreshDiagConflicts(state); };
    auto run_file_test = [&state](const std::wstring& p) { RunDiagnosticsFileTest(state, p); };
    refresh_diag_conflicts();
    load_diagnostics_log();

    SpecList diag_sections;
    diag_sections.push_back(Text{
        .text = Loc::Tr("diag.section.tester", "File Tester"),
        .role = TextRole::BodyStrong,
        .margin = Edges{.top = 0.0f, .bottom = 8.0f},
    });

    auto open_file_picker = [&state, &run_file_test]() {
        wchar_t pathBuf[MAX_PATH] = L"";
        std::wstring filter = Loc::TrW("diag.tester.filter_all", L"All Files (*.*)");
        filter.push_back(L'\0');
        filter += L"*.*";
        filter.push_back(L'\0');
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = state.window ? reinterpret_cast<HWND>(state.window->native_handle()) : nullptr;
        ofn.lpstrFilter = filter.c_str();
        ofn.lpstrFile = pathBuf;
        ofn.nMaxFile = MAX_PATH;
        ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
        if (GetOpenFileNameW(&ofn)) {
            run_file_test(pathBuf);
        }
    };

    // Empty state: dashed drop target (matches Windows 11 Settings drag-and-drop pattern)
    diag_sections
        .push_back(
            Grid{
                .columns = {GridLength::fraction(1.0f)},
                .rows = {GridLength::auto_()},
                .margin = Edges{.bottom = 8.0f},
                .visible = ui::bind(state.tester_file_path, [](const std::string& p) { return p.empty(); }),
                .content =
                    {
                        Cell{
                            .content =
                                ui::Rectangle{
                                    .fill = Color::from_rgba(128, 128, 128, 14),
                                    .stroke = Color::from_rgba(128, 128, 128, 90),
                                    .stroke_thickness = 1.0f,
                                    .stroke_style = StrokeStyle{.dash_array = {4.0f, 3.0f}},
                                    .radius_x = 6.0f,
                                    .radius_y = 6.0f,
                                },
                        },
                        Cell{
                            .content =
                                VerticalStack{
                                    .spacing = 8.0f,
                                    .child_alignment = Alignment::Center,
                                    .margin = Edges{.left = 24.0f, .top = 26.0f, .right = 24.0f, .bottom = 26.0f},
                                    .content =
                                        {
                                            Icon{
                                                .source = IconGlyph{U'\uE8E5', "Segoe Fluent Icons", 28.0f},
                                                .foreground = [](const Theme& t) { return t.colors().text; },
                                            },
                                            Text{
                                                .text = Loc::Tr("diag.drop.title", "Drag and drop to test"),
                                                .role = TextRole::BodyStrong,
                                            },
                                            Text{
                                                .text = Loc::Tr(
                                                    "diag.drop.subtitle",
                                                    "Drag a supported file from File Explorer and drop it here to test "
                                                    "thumbnail and preview rendering."),
                                                .role = TextRole::Caption,
                                                .wrapping = TextWrapping::Wrap,
                                                .foreground = [](const Theme& t) { return t.colors().text_secondary; },
                                            },
                                            Button{
                                                .variant = ButtonVariant::Neutral,
                                                .margin = Edges{.top = 4.0f},
                                                .on_click = open_file_picker,
                                                .content = Text{.text = Loc::Tr("diag.drop.browse", "Browse files")},
                                            },
                                        },
                                },
                        },
                    },
            });

    // Tested state: thumbnail preview + summary + actions
    diag_sections.push_back(Border{
            .background = [](const Theme& t) {
                return t.dark ? Color::from_rgba(255, 255, 255, 10) : Color::from_rgba(255, 255, 255, 160);
            },
            .border_brush = [](const Theme& t) {
                return t.dark ? Color::from_rgba(0, 0, 0, 88) : Color::from_rgba(0, 0, 0, 28);
            },
            .border_thickness = Thickness{1.0f},
            .corner_radius = 6.0f,
            .padding = Thickness{16.0f},
            .margin = Edges{.bottom = 8.0f},
            .visible = ui::bind(state.tester_file_path, [](const std::string& p) { return !p.empty(); }),
            .content =
                HorizontalStack{
                    .spacing = 20.0f,
                    .child_alignment = Alignment::Center,
                    .content =
                        {
                            Border{
                                .background = [](const Theme& t) {
                                    return t.dark ? Color::from_rgba(0, 0, 0, 60) : Color::from_rgba(0, 0, 0, 10);
                                },
                                .border_brush = [](const Theme& t) {
                                    return t.dark ? Color::from_rgba(255, 255, 255, 18) : Color::from_rgba(0, 0, 0, 18);
                                },
                                .border_thickness = Thickness{1.0f},
                                .corner_radius = 6.0f,
                                .width = 160.0f,
                                .height = 160.0f,
                                .content =
                                    Image{
                                        .source = state.tester_thumb_source,
                                        .stretch = Stretch::Uniform,
                                        .width = 148.0f,
                                        .height = 148.0f,
                                        .horizontal_alignment = Alignment::Center,
                                        .vertical_alignment = Alignment::Center,
                                    },
                            },
                            VerticalStack{
                                .spacing = 8.0f,
                                .content =
                                    {
                                        Text{
                                            .text = ui::bind(state.tester_file_path,
                                                             [](const std::string& p) { return p; }),
                                            .role = TextRole::BodyStrong,
                                            .wrapping = TextWrapping::Wrap,
                                        },
                                        Text{
                                            .text = ui::bind(state.tester_result_summary,
                                                             [](const std::string& s) { return s; }),
                                            .role = TextRole::Body,
                                            .wrapping = TextWrapping::Wrap,
                                            .foreground = [](const Theme& t) { return t.colors().text_secondary; },
                                        },
                                        HorizontalStack{
                                            .spacing = 8.0f,
                                            .margin = Edges{.top = 4.0f},
                                            .content =
                                                {
                                                    Button{
                                                        .variant = ButtonVariant::Accent,
                                                        .padding = Symmetric{.horizontal = 14.0f, .vertical = 0.0f},
                                                        .height = 32.0f,
                                                        .on_click = open_file_picker,
                                                        .content = Text{.text = Loc::Tr("diag.tester.browse",
                                                                                        "Browse File...")},
                                                    },
                                                    Button{
                                                        .variant = ButtonVariant::Neutral,
                                                        .padding = Symmetric{.horizontal = 12.0f, .vertical = 0.0f},
                                                        .height = 32.0f,
                                                        .on_click =
                                                            [&state, &run_file_test] {
                                                                run_file_test(
                                                                    WideFromUtf8(state.tester_file_path.get()));
                                                            },
                                                        .content = Text{.text = Loc::Tr("diag.tester.retest", "Re-test")},
                                                    },
                                                },
                                        },
                                    },
                            },
                        },
                },
        });

    diag_sections.push_back(Text{
        .text = Loc::Tr("diag.section.conflicts", "Thumbnail & Preview Conflict Detection"),
        .role = TextRole::BodyStrong,
        .margin = Edges{.top = 16.0f, .bottom = 8.0f},
    });

    static Property<bool> diag_conflicts_info_open{true};
    static Property<bool> diag_log_info_open{!state.diag_log_has_entries.get()};
    static Property<bool> diag_log_copied{false};
    static Property<std::string> diag_log_info_title{
        Loc::Tr("diag.log.empty_title", "No diagnostic events logged yet")};
    static Property<std::string> diag_log_info_message{
        Loc::Tr("diag.log.empty_msg", "Skipped files (size limit, exclusions) and render errors will appear here.")};
    static Property<InfoBarSeverity> diag_log_info_severity{InfoBarSeverity::Informational};

    diag_sections.push_back(SettingsCard{
        .header = Loc::Tr("diag.conflicts.header", "Shell Extension Conflicts"),
        .description =
            Loc::Tr("diag.conflicts.desc",
                    "Check if other apps or Windows defaults are overriding ShellThumbs thumbnails or previews"),
        .icon = IconGlyph{U'\uE7BA', "Segoe Fluent Icons", 18.0f},
        .content =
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
                                [refresh_diag_conflicts] {
                                    refresh_diag_conflicts();
                                    diag_conflicts_info_open = true;
                                },
                            .content = Text{.text = Loc::Tr("diag.conflicts.scan_now", "Scan Now")},
                        },
                        Button{
                            .variant = ButtonVariant::Accent,
                            .padding = Symmetric{.horizontal = 12.0f, .vertical = 0.0f},
                            .height = 32.0f,
                            .enabled = ui::bind(state.conflicts_count, [](int c) { return c > 0; }),
                            .on_click =
                                [&state, refresh_diag_conflicts] {
                                    NativeRegistryService::ResolveConflicts(state.formats);
                                    refresh_diag_conflicts();
                                    diag_conflicts_info_open = true;
                                },
                            .content = Text{.text = Loc::Tr("diag.conflicts.resolve_all", "Use ShellThumbs")},
                        },
                    },
            },
    });

    diag_sections.push_back(InfoBar{
        .title = ui::bind(state.conflicts_count,
                          [](int c) {
                              return c == 0 ? Loc::Tr("diag.conflicts.none_title", "No conflicts detected")
                                            : Loc::Fmt("diag.conflicts.count_title", "{} conflict(s) detected", c);
                          }),
        .message = ui::bind(state.diag_conflicts_summary, [](const std::string& s) { return s; }),
        .is_open = diag_conflicts_info_open,
        .severity = ui::bind(state.conflicts_count,
                             [](int c) { return c == 0 ? InfoBarSeverity::Success : InfoBarSeverity::Warning; }),
        .closable = true,
        .margin = Edges{.bottom = 8.0f},
    });

    diag_sections.push_back(Text{
        .text = Loc::Tr("diag.section.log", "Diagnostics Log"),
        .role = TextRole::BodyStrong,
        .margin = Edges{.top = 16.0f, .bottom = 8.0f},
    });

    diag_sections.push_back(SettingsCard{
        .header = Loc::Tr("diag.log.header", "Diagnostics logging"),
        .description = Loc::Tr("diag.log.desc",
                               "Record skipped files (size limit, exclusions) and render errors to diagnostics.log"),
        .icon = IconGlyph{U'\uE9D9', "Segoe Fluent Icons", 18.0f},
        .content =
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
                                [load_diagnostics_log, &state] {
                                    load_diagnostics_log();
                                    diag_log_info_title =
                                        Loc::Tr("diag.log.refreshed_title", "Diagnostics log refreshed");
                                    diag_log_info_message =
                                        state.diag_log_has_entries.get()
                                            ? Loc::Tr("diag.log.refreshed_msg",
                                                      "Loaded latest entries from diagnostics.log.")
                                            : Loc::Tr("diag.log.empty_title", "No diagnostic events logged yet");
                                    diag_log_info_severity = InfoBarSeverity::Informational;
                                    diag_log_info_open = true;
                                },
                            .content = Text{.text = Loc::Tr("common.refresh", "Refresh")},
                        },
                        Button{
                            .variant = ButtonVariant::Neutral,
                            .padding = Symmetric{.horizontal = 12.0f, .vertical = 0.0f},
                            .height = 32.0f,
                            .on_click =
                                [load_diagnostics_log] {
                                    PlatformService::ClearDiagnosticsLog();
                                    load_diagnostics_log();
                                    diag_log_info_title = Loc::Tr("diag.log.cleared_title", "Diagnostics log cleared");
                                    diag_log_info_message = Loc::Tr("diag.log.cleared_msg",
                                                                    "All diagnostic log entries have been removed.");
                                    diag_log_info_severity = InfoBarSeverity::Success;
                                    diag_log_info_open = true;
                                },
                            .content = Text{.text = Loc::Tr("diag.log.clear", "Clear Log")},
                        },
                        FluentToggle(state.diagnostics_logging,
                                     [&state](bool on) {
                                         state.diagnostics_logging = on;
                                         NativeRegistryService::SetSettingInt(L"DiagnosticsLogging", on ? 1 : 0);
                                         NativeRegistryService::NotifySettingsChanged(false);
                                     }),
                    },
            },
    });

    diag_sections.push_back(InfoBar{
        .title = diag_log_info_title,
        .message = diag_log_info_message,
        .is_open = diag_log_info_open,
        .severity = diag_log_info_severity,
        .closable = true,
        .margin = Edges{.bottom = 8.0f},
    });

    diag_sections.push_back(Border{
            .background = [](const Theme& t) {
                return t.dark ? Color::from_rgba(255, 255, 255, 10) : Color::from_rgba(255, 255, 255, 180);
            },
            .border_brush = [](const Theme& t) {
                return t.dark ? Color::from_rgba(0, 0, 0, 52) : Color::from_rgba(0, 0, 0, 20);
            },
            .border_thickness = Thickness{1.0f},
            .corner_radius = 6.0f,
            .padding = Thickness{14.0f},
            .visible = state.diag_log_has_entries,
            .content =
                VerticalStack{
                    .spacing = 10.0f,
                    .content =
                        {
                            Grid{
                                .columns = {GridLength::fraction(1.0f), GridLength::auto_()},
                                .content =
                                    {
                                        Cell{.column = 0,
                                             .content =
                                                 Text{
                                                     .text = Loc::Tr("diag.log.recent", "Recent Events (newest first)"),
                                                     .role = TextRole::BodyStrong,
                                                     .vertical_alignment = Alignment::Center,
                                                 }},
                                        Cell{.column = 1,
                                             .content =
                                                 Button{
                                                     .variant = ButtonVariant::Subtle,
                                                     .padding = Symmetric{.horizontal = 0.0f, .vertical = 0.0f},
                                                     .width = 30.0f,
                                                     .height = 30.0f,
                                                     .tool_tip = ui::bind(diag_log_copied, [](bool c) -> std::string {
                                                         return c ? Loc::Tr("diag.log.copied", "Copied")
                                                                  : Loc::Tr("diag.log.copy_tooltip", "Copy diagnostics log");
                                                     }),
                                                     .accessibility = {.name = Loc::Tr("diag.log.copy_tooltip", "Copy diagnostics log")},
                                                     .on_click =
                                                         [&state, copy_reset_sub = std::make_shared<ui::Subscription>()] {
                                                             HWND hwnd =
                                                                 state.window ? state.window->native_handle() : nullptr;
                                                             if (PlatformService::CopyTextToClipboard(
                                                                     hwnd, state.diag_log_text.get())) {
                                                                 diag_log_copied = true;
                                                                 if (state.window) {
                                                                     *copy_reset_sub = state.window->after(
                                                                         std::chrono::seconds(2),
                                                                         [] { diag_log_copied = false; });
                                                                 }
                                                             }
                                                         },
                                                     .content =
                                                         Icon{
                                                             .source = ui::bind(diag_log_copied, [](bool c) -> IconSource {
                                                                 return IconGlyph{c ? U'\uE73E' : U'\uE8C8',
                                                                                  "Segoe Fluent Icons", 14.0f};
                                                             }),
                                                         },
                                                 }},
                                    },
                            },
                            Text{
                                .text = ui::bind(state.diag_log_text,
                                                 [](const std::string& raw) -> std::string {
                                                     struct Entry {
                                                         std::string ts, kind, ext, detail, file;
                                                         int count{1};
                                                     };
                                                     std::vector<Entry> entries;
                                                     std::istringstream iss(raw);
                                                     std::string line;
                                                     while (std::getline(iss, line)) {
                                                         if (!line.empty() && line.back() == '\r') line.pop_back();
                                                         if (line.empty() || line.rfind("... (", 0) == 0) continue;
                                                         std::vector<std::string> parts;
                                                         size_t start = 0;
                                                         while (parts.size() < 4) {
                                                             size_t sep = line.find(" | ", start);
                                                             if (sep == std::string::npos) break;
                                                             parts.push_back(line.substr(start, sep - start));
                                                             start = sep + 3;
                                                         }
                                                         parts.push_back(line.substr(start));
                                                         if (parts.size() == 5) {
                                                             Entry e{parts[0], parts[1], parts[2], parts[3], parts[4], 1};
                                                             if (!entries.empty() && entries.back().kind == e.kind &&
                                                                 entries.back().ext == e.ext &&
                                                                 entries.back().detail == e.detail &&
                                                                 entries.back().file == e.file) {
                                                                 entries.back().ts = e.ts;
                                                                 entries.back().count++;
                                                             } else {
                                                                 entries.push_back(std::move(e));
                                                             }
                                                         } else {
                                                             entries.push_back({"", "", "", line, "", 1});
                                                         }
                                                     }
                                                     std::string out;
                                                     int shown = 0;
                                                     for (auto it = entries.rbegin(); it != entries.rend() && shown < 40;
                                                          ++it, ++shown) {
                                                         if (!out.empty()) out += "\n\n";
                                                         if (it->file.empty() && it->ts.empty()) {
                                                             out += it->detail;
                                                         } else {
                                                             std::string fileLabel =
                                                                 it->file.empty()
                                                                     ? Loc::Tr("diag.log.unknown_file", "(unknown file)")
                                                                     : it->file;
                                                             out += "[" + it->kind + " \xC2\xB7 " + it->ext + "]  " +
                                                                    fileLabel;
                                                             if (it->count > 1) {
                                                                 out += "  (\xC3\x97" + std::to_string(it->count) + ")";
                                                             }
                                                             out += "\n    " + it->detail + "  \xC2\xB7  " + it->ts;
                                                         }
                                                     }
                                                     return out;
                                                 }),
                                .role = TextRole::Body,
                                .wrapping = TextWrapping::Wrap,
                                .foreground = [](const Theme& t) { return t.colors().text_secondary; },
                            },
                        },
                },
        });

    return BuildSettingsPageShell(Loc::Tr("diag.title", "Diagnostics & Tester"), std::move(diag_sections));
}

} // namespace ShellThumbs::App
