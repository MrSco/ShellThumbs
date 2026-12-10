# ShellThumbs Build Guide

This guide documents the requirements and commands for building ShellThumbs.

## Build Requirements
- Windows 10 or later, x64.
- Visual Studio 2026 or Build Tools for Visual Studio 2026, with the MSVC v145 x64 toolset and MSBuild. The project targets v145.
- Windows SDK, including the resource compiler and SDK libraries. Store packaging also requires `makeappx.exe` and `makepri.exe`.
- Git, for cloning submodules and applying the libwinui patch.
- Windows PowerShell 5.1 or PowerShell 7.
- CMake 3.28 or newer and network access for a clean build. The initial build downloads the pinned libwinui dependencies.

`build.ps1` initializes the MSVC environment with `vcvars64.bat` and runs the build from PowerShell.

## Clone the Repository

Clone the repository recursively to initialize its submodules:

```powershell
git clone --recurse-submodules https://github.com/jishnu-kv/ShellThumbs.git
Set-Location ShellThumbs
```

For an existing checkout, initialize the submodules with:

```powershell
git submodule update --init --recursive
```

## Project Layout

- `src\app\` and `src\ui\`: Win32 management app, its state, services, pages, and controls.
- `src\common\`: shared format registry, COM identifiers, and preview host.
- `src\formats\`: format-specific parsers and renderers.
- `src\shell\`: Windows Shell COM providers and DLL entry points.
- `third_party\libwinui\`: libwinui submodule; other `third_party\` folders contain native dependencies.
- `Samples\` and `tests\samples\`: format fixtures; `tests\` contains the test programs and runner.
- `docs\` and `scripts\`: contributor/build documentation and repository checks.

`ShellThumbs.sln` builds the shell-extension DLL project. Use the root `build.ps1` for the supported end-to-end app/DLL and packaging builds.

The app build applies the ShellThumbs libwinui patch and builds only the `winui` library target. It disables libwinui tests, examples, and modules, enables unity builds and precompiled headers, and uses up to six build workers (limited by the available processor count). CMake downloads the pinned stb and C++/WinRT dependencies on the first build. Subsequent builds reuse generated files and rebuild the library only when its sources or configuration require it. `-Fast` speeds up app and DLL compilation; it does not change libwinui's optimization settings.

## Unified Build (`build.ps1`)

All builds and MSIX packaging are managed by `build.ps1`:

Close ShellThumbs before starting a build. A running instance prevents the executable from being replaced.

| Argument | Values / Default | Description |
| :--- | :--- | :--- |
| `-Target` | `github` (default), `store`, `all` | Selects GitHub/WinGet release, Microsoft Store MSIX, or both. |
| `-Version` | `"1.0.0.0"` | Package/binary version for Store MSIX builds. |
| `-Fast` | Switch | Disables LTCG (`/p:WholeProgramOptimization=false`) and uses `/Od` for fast dev iteration. |
| `-SkipDll` | Switch | Skips `ShellThumbs.dll` when only `src/app/` or `src/ui/` changed. |
| `-SkipApp` | Switch | Builds only `ShellThumbs.dll` (skips `ShellThumbs.exe`; note `ShellThumbs.exe` embeds the DLL, so re-link without `-SkipApp` for app testing). |
| `-PurgeAndRestart` | Switch | After a successful build, closes/restarts Explorer and clears its thumbnail/icon caches. |
| `-Sign` | Switch | Signs `release\ShellThumbs.msix` with `release\ShellThumbs_Test.pfx` for local sideloading. |

### 1. GitHub / WinGet Release (Default)
Builds `ShellThumbs.dll`, `release\ShellThumbs.exe` (with all 171 primary formats and 636 code extensions unlocked and GitHub Releases SHA-256 auto-updating), and compiles `release\ShellThumbsSetup.exe` via Inno Setup 6 when `ISCC.exe` is installed:
```powershell
.\build.ps1 -Target github
```

### 2. Microsoft Store Paid-Only Release
Builds `ShellThumbs.dll`, the Store-configured `ShellThumbs.exe` (auto-updated by Microsoft Store), and packages `release\ShellThumbs.msix`:
```powershell
.\build.ps1 -Target store -Version 1.0.0.0
```
Pass `-Sign` to sign the MSIX with `release\ShellThumbs_Test.pfx` for local sideload testing.

### 3. Build Both Targets
```powershell
.\build.ps1 -Target all
```
Use `-SkipDll` when only `src/app/` changed and `release\ShellThumbs.dll` is already up to date.

## Testing
Build the DLL first; the test runner compiles its test programs but does not build the ShellThumbs DLL:

```powershell
.\build.ps1 -Target github -SkipApp -Fast
```

Run the automated thumbnail and preview test suite from the repository root:
```cmd
:: Full suite (thumbnails, previews, and source-code previews)
tests\run_tests.bat

:: Test only selected extensions (with or without the leading dot)
tests\run_tests.bat svg md csv
```

The full run includes helper/app unit tests, thumbnail tests, preview tests, source-code preview tests, and a blank-image check. A filtered run limits thumbnail/preview tests and skips source-code preview tests. Rendered images are written to `tests\output\thumbnails\` and `tests\output\previews\`.

There is no automated Explorer integration test yet. If your change affects shell registration or Explorer behavior, test it manually in File Explorer.
