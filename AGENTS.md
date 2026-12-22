# AGENTS.md - ShellThumbs Project Guide

> **This is MrSco's fork** of [jishnu-kv/ShellThumbs](https://github.com/jishnu-kv/ShellThumbs) (MIT: keep `LICENSE` and its notice). `upstream` is fetch-only. Push, tag or release only when asked to.
> Follow the rules at the top of [SECURITY.md](SECURITY.md). Every fix to a reader gets a broken file: models in `tests/hostile_models.cpp`, everything else in `tests/broken/`.
> Test in RustyFiles as well as File Explorer: it starts previewers with a plain `CoCreateInstance`.

## 1. Project Overview & Philosophy

`ShellThumbs` is an open-source Windows Shell extension suite with a native C++23 Win32 management application. It provides thumbnail providers (`IThumbnailProvider`) and preview handlers (`IPreviewHandler`) for Windows File Explorer.

- **Primary Goal**: Generate thumbnails and interactive previews for 2D, 3D, CAD, vector, CNC, RAW, font, and document formats.
- **Binary Architecture**:
  - **Native Engine (`ShellThumbs.dll`)**: Native C++23 COM in-process server using Direct2D, DirectWrite, Direct3D 11, GDI+, and format-specific parsers.
  - **Management Frontend (`release/ShellThumbs.exe`)**: Native C++23 Win32 desktop application using `libwinui` (`third_party/libwinui`), Fluent UI controls (`src/ui/`), Direct2D/DirectWrite, Per-Monitor V2 DPI awareness, embedded `ShellThumbs.dll` (`app.rc` `RCDATA 100`), and native Win32 registry management (`NativeRegistryService.h/.cpp`).
- **Process Isolation**: Preview handlers run safely inside Windows' surrogate process (`prevhost.exe` via AppID `{7e3405d6-e76f-4876-a92f-fc40111e9e3c}`).

---

## 2. Directory Structure & Layout

```
ShellThumbs/
├── .github/                      <- CI/release workflows and pull request templates
├── src/                          <- Source code for all production components
│   ├── app/                      <- Native C++23 Win32 Management Application
│   │   ├── main.cpp              <- WinMain entry point
│   │   ├── MainWindow.cpp        <- Window shell, TitleBar, NavigationShell & page routing
│   │   ├── WindowUtils.hpp/.cpp  <- Window centering & DPI helpers
│   │   ├── Utf8.hpp              <- UTF-8 / UTF-16 conversion helpers
│   │   ├── state/                <- Reactive state & domain metadata (`AppState.hpp/.cpp`, `FormatMeta.hpp/.cpp`, `Settings.hpp`)
│   │   ├── services/             <- OS/network/registry services (`NativeRegistryService.h/.cpp`, `PlatformService.hpp/.cpp`, `UpdateChecker.hpp/.cpp`)
│   │   └── resources/            <- `app.rc`, `app.manifest` (`AppLogo` via `RCDATA 101`)
│   ├── ui/                       <- All UI Controls & Pages
│   │   ├── controls/             <- Reusable generic Fluent controls (`FluentControls.hpp` umbrella + `SettingsCard.hpp`, `SettingsExpander.hpp`, `Segmented.hpp`, `FluentContentDialog.hpp`)
│   │   └── pages/                <- App screens (`FormatsPage`, `CustomizationsPage`, `FileSizePage`, `DiagnosticsPage`, `SettingsPage`)
│   ├── common/                   <- Shared definitions across DLL and App
│   │   ├── FormatRegistry.h/.cpp <- Central registry of 172 primary formats, `FormatCategory` tags, CLSIDs, and dispatchers
│   │   ├── Guids.h               <- CLSID / IID definitions for all thumbnail providers and preview handlers
│   │   ├── CodeExtensions.h      <- Registry of 636 code and script extensions (split into 3 CodeGroup buckets)
│   │   └── ShellPreviewHost.h/.cpp <- Double-buffered preview canvas host with aspect-fit rendering
│   ├── formats/                  <- Modular format parsers and renderers (3D, CAD, CNC, vector, raster, RAW, office, font, markdown, csv, code)
│   ├── shell/                    <- Windows Shell COM infrastructure (UniversalHandlers.cpp, dllmain.cpp)
│   └── assets/                   <- CANONICAL SOURCE OF TRUTH for all format vector SVG icons (32x32)
├── tests/                        <- Regression and automated verification suite
│   ├── samples/                  <- Small test fixtures used by the automated test suite
│   └── output/                   <- Rendered PNG validation artifacts (`thumbnails/`, `previews/`)
├── Samples/                      <- Real-world sample files across supported formats
├── third_party/                  <- Native dependencies and the `libwinui` Git submodule
├── scripts/                      <- Repository hygiene, catalog export, and format sync tools
├── docs/                         <- Architecture, build, format, and release documentation
├── scratch/                      <- Temporary scratch tools and registry diagnostic utilities
├── release/                      <- Build outputs (`ShellThumbs.dll`, `ShellThumbs.exe`, `ShellThumbsSetup.exe`)
├── ShellThumbs.sln               <- Visual Studio solution for the ShellThumbs.dll project
├── ShellThumbs.vcxproj           <- Native ShellThumbs.dll MSBuild project
├── build.ps1                     <- Unified build & packaging script (`-Target portable | installer | all`)
└── CONTRIBUTING.md               <- Contributor onboarding and test workflow
```

---

## 3. Build & Distribution Architecture (`build.ps1`)

**Single-Script Policy**: Use `build.ps1` for all builds and installer packaging. Do not add separate `build_app.bat`, `build_dll.bat`, `build_pro_preview.bat`, `package_msix.bat`, or `package_msix.ps1` scripts.

**Build Requirements**: The build script uses the MSVC v145 x64 toolset, MSBuild, the Windows SDK, Git, and PowerShell 5.1 or later. A clean build also requires CMake 3.28 or later and network access to download libwinui dependencies. Installer packaging requires Inno Setup 6 (`ISCC.exe`).

- **Portable EXE** (`.\build.ps1 -Target portable`):
  - Defines `/DSHELLTHUMBS_APP /DSHELLTHUMBS_ENABLE_UPDATE_CHECK`.
  - Outputs `release\ShellThumbs.exe` (embeds `release\ShellThumbs.dll`) and `release\ShellThumbs.dll`.
  - Includes a WinHTTP GitHub Releases auto-updater (`CheckGitHubUpdateDetailedAsync`, SHA-256 CNG verification, Stage-2 self-update / `ShellThumbsSetup.exe` silent install, and last-10-releases notes) in `MainWindow` and Settings → About.
- **Windows Installer** (`.\build.ps1 -Target installer -Version 1.0.0.0`):
  - Builds `ShellThumbs.dll` + `release\ShellThumbs.exe` and compiles `scripts/installer.iss` via Inno Setup 6 (`ISCC.exe`) into `release\ShellThumbsSetup.exe`.
- **Build Both** (`.\build.ps1 -Target all`, default): builds both `release\ShellThumbs.exe` and `release\ShellThumbsSetup.exe` (use `-SkipDll` when only `src/app/` or `src/ui/` changed, `-SkipApp` for DLL-only builds, and `-Fast` to disable LTCG/`/O2` during dev iteration).
- **Targeted Tests**: `tests\run_tests.bat [ext1 ext2 ...]` (e.g. `tests\run_tests.bat svg md csv`) filters `test_thumbnails.exe` and `test_previews.exe` to specific extensions.
- **CLI Reinstall / Explorer Restart**: `ShellThumbs.exe` uses the Windows GUI subsystem, so PowerShell does not wait for it by default. Use `Start-Process -FilePath ".\release\ShellThumbs.exe" -ArgumentList "--install-all","--quiet" -Wait -PassThru` when the install operation must complete before continuing. `InstallAllFormats` restarts Explorer and clears thumbnail caches.

---

## 4. Strict Workspace Hygiene Rules

1. **Project Naming**: Sole product name is **ShellThumbs** (`ShellThumbs.dll`, `ShellThumbs.exe`, `ShellThumbs.vcxproj`, `ShellThumbs.sln`).
2. **Sample Files (`Samples/`)**: Store real-world sample files for testing each format and verify rendering changes against them.
3. **Automated Testing (`tests/run_tests.bat`)**: Every format must be testable via `FormatRegistry::GetAllFormats()`, outputting `tests/output/thumbnails/<ext>_thumb.png` and `tests/output/previews/<ext>_preview.png`.
4. **Single Source of Truth for Assets**: `src/assets/` is the sole location for format SVG icons. Never duplicate an `assets/` folder in the project root.
5. **Clean Root Directory**: Intermediate build artifacts (`.obj`, `.ilk`, `.pdb`, `.exp`, `.lib`) belong in `x64/` or `release/`, never in the root.

---

## 5. Supported Formats Architecture

ShellThumbs supports **172 primary formats** plus **636 developer code & script extensions** (see [docs/FORMATS.md](file:///i:/ShellThumbs/docs/FORMATS.md) for the full matrix and verification status):

- **3D Models & Meshes** (`formats/model/` for STL, 3MF, GLB, glTF, FBX, OBJ, PLY and drawing STEP; `formats/model3d/`, `c4d/`, `rhino3dm/`, `amf/`, `blend/`, `wrl/`): Direct3D 11 interactive orbit/pan/zoom & embedded frame extractors (`.obj`, `.fbx`, `.glb`, `.gltf`, `.stl`, `.3mf`, `.ply`, `.dae`, `.3ds`, `.usd`, `.usdz`, `.amf`, `.ms3d`, `.flt`, `.blend`, `.c4d`, `.3dm`, `.skp`, `.max`).
- **CAD & Engineering** (`formats/step/`, `dxf/`, `dwg/`, `solidworks/`, `ipt/`, `f3d/`, `fcstd/`, `artmisc/`, `zipdoc/`): `.step`, `.stp`, `.igs`, `.iges`, `.dwg`, `.dxf`, `.dwf`, `.dwt`, `.sldprt`, `.sldasm`, `.slddrw`, `.sldlfp`, `.ipt`, `.iam`, `.idw`, `.ipn`, `.par`, `.psm`, `.asm`, `.dft`, `.catpart`, `.catproduct`, `.catdrawing`, `.f3d`, `.fcstd`, `.rvt`, `.rfa`, `.rte`, `.rft`.
- **Vectors & Publishing** (`formats/svg/`, `vector/`, `indd/`, `cdr/`, `pdf/`): `.svg`, `.ai`, `.eps`, `.cdr`, `.indd`, `.idml`, `.pdf`.
- **Raster, Animation & Art** (`formats/psd/`, `qoi/`, `pcx/`, `wbmp/`, `gif/`, `apng/`, `kra/`, `xcf/`, `procreate/`, `heic/`, `texture/`, `artmisc/`, `sbsar/`): `.psd`, `.psb`, `.qoi`, `.pcx`, `.wbmp`, `.gif`, `.apng`, `.kra`, `.xcf`, `.procreate`, `.heic`, `.heif`, `.cur`, `.tga`, `.dds`, `.hdr`, `.exr`, `.afdesign`, `.afphoto`, `.afpub`, `.clip`, `.pdn`, `.sbsar`.
- **Documents & Office** (`formats/zipdoc/`, `epub/`, `cbz/`, `markdown/`, `csv/`): `.docx`, `.xlsx`, `.pptx`, `.ppt`, `.dotx`, `.xltx`, `.potx`, `.vsdx`, `.xps`, `.oxps`, `.odt`, `.ods`, `.odp`, `.odg`, `.ott`, `.ots`, `.otp`, `.otg`, `.ora`, `.epub`, `.cbz`, `.xmind`, `.sketch`, `.fig`, `.xd`, `.pages`, `.numbers`, `.key`, `.lxf`, `.tilt`, `.csv`, `.tsv`, `.md` (+8 aliases).
- **CNC & 3D Printing** (`formats/gcode/`, `artmisc/`): `.gcode`, `.bgcode`, `.nc`, `.tap`, `.gco`, `.ngc`, `.ufp`, `.sl1`, `.sl1s`, `.ctb`, `.cbddlp`, `.photon`, `.pwmx`, `.pwma`, `.pws`, `.goo`, `.lbrn`, `.lbrn2`, `.crv`, `.crv3d`.
- **Camera RAW** (`formats/raw/`): `.cr2`, `.cr3`, `.nef`, `.arw`, `.dng`, `.orf`, `.rw2`, `.pef`, `.raf`, `.crw`, `.dcr`, `.erf`, `.rwl`, etc.
- **Fonts & Code** (`formats/font/`, `code/`): `.ttf`, `.otf`, plus 636 code/script extensions.

### FormatDescriptor (`src/common/FormatRegistry.h`)

```cpp
struct FormatDescriptor {
    const wchar_t* extension;
    const wchar_t* displayName;
    const wchar_t* badgeText;
    const wchar_t* handlerName;
    GUID clsidThumbnail;
    GUID clsidPreview;
    ThumbnailRenderFunc renderThumbnail;
    PreviewRenderFunc renderPreview;
    bool preferFilePath;
    FormatCategory category = FormatCategory::Document;
};
```

To add or remove a format, update **all** of these references in sync:

1. `src/common/Guids.h` — add/remove CLSIDs.
2. `src/formats/<format>/` — implement/remove decoder and renderer.
3. `src/common/FormatRegistry.cpp` — add/remove the `FormatDescriptor` entry in the single `s_formats` table using `ST_HANDLERS(...)` and `FormatCategory`.
4. `src/app/state/FormatMeta.cpp` — update display metadata (category grouping in `AppState` is automatic via `FormatCategory`).
5. `Samples/` or `tests/samples/` + `tests/run_tests.bat` — add/remove sample files and verify thumbnail/preview output.
6. `README.md`, `docs/FORMATS.md`, `docs/formats.json`, and `AGENTS.md` — update extension lists and counts.
7. Run `python scripts/check_format_sync.py --strict-docs` to verify `FormatRegistry.cpp`, `README.md`, `docs/FORMATS.md`, `docs/formats.json`, and `tests/test_app.cpp` match.

---

## 6. Coding Standards & Critical Guardrails

- **C++ Standards & COM Safety**: Compile the DLL as C++23. Use MSVC's `/std:c++latest` mode for the management app and tests to meet `libwinui`'s public C++23 requirement. Use `HRESULT` error codes and `Microsoft::WRL::ComPtr` / RAII wrappers; do not throw exceptions across COM boundaries.
- **Preview Isolation**: Support `prevhost.exe` surrogate hosting (`AppID = "{7e3405d6-e76f-4876-a92f-fc40111e9e3c}"`).
- **Never Register `ShellEx` Under `UserChoice` ProgIDs**: Windows 10/11 UWP apps (e.g., Windows Photos) share a single `AppX...` ProgID across unrelated extensions (`.svg`, `.jpg`, `.png`, `.webp`). Writing `ShellEx\{E357FCCD-...}` or `{8895B1C6-...}` under `HKCU\Software\Classes\<UserChoice ProgId>` hijacks thumbnails for all formats using that app. Register Shell extensions strictly under `HKCU\Software\Classes\<ext>\ShellEx` and `HKCU\Software\Classes\SystemFileAssociations\<ext>\ShellEx`. Use `scripts/Reset-ThumbnailRegistry.ps1` to purge corrupted ProgID `ShellEx` keys and `thumbcache_*.db`.
- **Dynamic CLSID Lookup (`NativeRegistryService`)**: `IsOurClsid()` must query `FormatRegistry::GetAllFormats()` dynamically rather than maintaining a separate hardcoded CLSID list.
- **Native Process Termination**: Use `CreateToolhelp32Snapshot` + `TerminateProcess` (`TerminateProcessesByName`) instead of `system("taskkill ...")`.
- **Async Window Callback Safety**: Never capture raw `Window&` references across async `std::thread` callbacks (`RefreshLicenseAsync`, `CheckGitHubUpdateAsync`); capture `WindowRef` (`std::shared_ptr<WindowRef>`) and verify `IsWindow(...)` before posting back to the UI thread.
- **Theme Change Loop Prevention**: Never call `SetWindowTheme` inside `WM_THEMECHANGED` (`0x031A`), as it recursively posts `WM_THEMECHANGED` and causes a stack overflow.
- **Worker Thread Pinning**: Background threads in `ShellThumbs.dll` must pin the module via `GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, ...)` and exit via `FreeLibraryAndExitThread(hDll, 0)`.
- **Scroll Notification Precision**: In `WM_VSCROLL`, extract `HIWORD(wParam)` for `SB_THUMBPOSITION` (do not rely solely on `GetScrollInfo(..., SIF_TRACKPOS)`).
- **Direct2D SVG Invariants**: Pre-sanitize `rgb()`/`rgba()` CSS colors to `#RRGGBB` + `fill-opacity`/`stroke-opacity`, and strip unsupported `<filter>` attributes before loading into `ID2D1SvgDocument`.
- **Direct2D/DirectWrite Markdown**: Specify `D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT`, separate layout (`ComputeDocumentLayout`) from $O(1)$ viewport culling (`RenderDocumentViewport`), center viewports >880px (`min 36px` margin), bridge inline link underlines on the text baseline, and support `<details>`/`<summary>` hit targets.
- **Win32 Window Cleanup**: Deallocate `GWLP_USERDATA` state in `WM_NCDESTROY` (never `WM_DESTROY`).
- **UI & Explorer Invariants**: Keep UI settings strictly tied to active engine settings; gate debug/test overrides behind `#ifdef _DEBUG`; render `.csv`/`.tsv` without synthetic trailing blank rows; render `.ttf`/`.otf` using the Windows Font Viewer waterfall (12–72 pt).
- **Website Mockup Invariants**: Dark titanium palette (`#0d0e10`, `#131417`, `#17181c`), `#46ab8b` Emerald Mica accent only for active Explorer UI elements, and direct aspect-fitted preview pane rendering.
- **Tooling**: Always pass `encoding="utf-8"` in Python file/subprocess calls on Windows.
- **No `Walkthrough.md`**: Never create `Walkthrough.md` after task completion (user global rule).
- **Fix Errors Proactively**: Never stop to report a compiler or test error without fixing it and verifying the build/test passes.

---

## 7. Product Boundaries, Modularity & Definition of Done

- **Product Boundaries**: Native Win32/COM/DirectX only (no WebView/Electron/background services), zero telemetry, identical feature set across GitHub and Microsoft Store builds, and `HKCU`-only shell registration.
- **UI & App Modularity**: Keep all UI controls under `src/ui/controls/` and page builders under `src/ui/pages/`, with shared reactive state in `src/app/state/AppState.hpp` and OS/registry services in `src/app/services/`; do not accumulate page builders or unrelated business logic back into `MainWindow.cpp`.
- **Privacy & Diagnostics**: Never log file contents or personal data in shipped builds; `diagnostics.log` is strictly for skip/error diagnostics and must remain user-clearable.
- **Definition of Done**:
  - Run `.\build.ps1 -Target portable -SkipDll -Fast` (app-only changes) or `.\build.ps1 -Target all` (when `ShellThumbs.dll` or shared headers changed) and verify exit code `0`.
  - Run `python scripts/check_repo_hygiene.py` and `python scripts/check_format_sync.py --strict-docs`.
  - When format decoders, `FormatRegistry`, or `src/app/services/` changed, run `tests\run_tests.bat [ext...]` (which includes `test_helpers.exe`, `test_app.exe`, `test_thumbnails.exe`, and `test_previews.exe`).
  - Report honestly what was built and verified vs. what was not run.
- **Per-Module Architecture Invariants**:
  - `src/shell/`: Never throw across COM boundaries; always pin `ShellThumbs.dll` via `GetModuleHandleExW` in background threads and exit with `FreeLibraryAndExitThread`; isolate preview handlers in `prevhost.exe` (`AppID = {7e3405d6-e76f-4876-a92f-fc40111e9e3c}`).
  - `src/formats/`: Respect configured max file-size limits, skip network/cloud placeholders when enabled, and never mutate global process state.
  - `src/app/state/`: Own reactive `Property<T>` UI state and category indices (`FormatCategory` in `FormatRegistry.h`) inside `AppState`; keep `MainWindow.cpp` strictly as window shell + navigation routing.
  - `src/app/services/`: Own all `HKCU` registry writes (`NativeRegistryService`), Win32 dialogs/filesystem/URL side effects (`PlatformService`), and WinHTTP update checks (`UpdateChecker`).
  - `src/ui/`: Keep controls (`src/ui/controls/`) and pages (`src/ui/pages/`) as declarative view builders over `AppState` and service calls.
- **Branching & Consolidated Release Runbook**:
  - Keep `master` linear and releasable.
  - Before cutting a release:
    1. Run `python scripts/check_repo_hygiene.py` and `python scripts/check_format_sync.py --strict-docs`.
    2. Build clean release binaries via `.\build.ps1 -Target all -Version <X.Y.Z.0>`.
    3. Run `tests\run_tests.bat` and verify zero blank outputs or unit-test failures.
    4. Tag `v<X.Y.Z>` on `main` (triggers GitHub release `ShellThumbsSetup.exe` + `ShellThumbs.exe` + `SHA256SUMS.txt`).
