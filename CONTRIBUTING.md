# Contributing to ShellThumbs

This guide documents the repository structure, build process, and test workflow.

## 1. Prerequisites

- Windows 10 or 11, x64.
- Visual Studio 2026 or Build Tools for Visual Studio 2026, with the MSVC v145 x64 toolset and MSBuild.
- Windows SDK, including the resource compiler and SDK libraries. Store packaging also requires `makeappx.exe` and `makepri.exe`.
- CMake 3.28 or newer and network access for a clean build.
- Git, for cloning submodules and applying the libwinui patch.
- Windows PowerShell 5.1 or PowerShell 7.

`build.ps1` initializes the MSVC environment with `vcvars64.bat` and runs the build from PowerShell.

## 2. Clone and Build

The libwinui dependency is a Git submodule. Clone the repository recursively to initialize it:

```powershell
git clone --recurse-submodules https://github.com/jishnu-kv/ShellThumbs.git
Set-Location ShellThumbs
```

If the checkout does not contain the submodule, initialize it with:

```powershell
git submodule update --init --recursive
```

Build both the Shell extension DLL and the Win32 management app:

```powershell
.\build.ps1 -Target all
```

For a faster iterative app/DLL build:

```powershell
.\build.ps1 -Target portable -Fast
```

`-Fast` disables link-time optimization and uses unoptimized code for the app and DLL. On a clean checkout, CMake downloads its dependencies and builds libwinui. The script applies the ShellThumbs patch and builds only the library target required by the app.

Close ShellThumbs before starting a build. A running instance prevents the executable from being replaced.

`ShellThumbs.sln` contains only the shell-extension DLL project. Use `build.ps1` to build both the app and DLL.

Useful build options:

| Command | What it does |
| --- | --- |
| `.\build.ps1 -Target all` | Build the app, DLL, and installer. |
| `.\build.ps1 -Target portable -SkipDll -Fast` | Build the portable app using the existing DLL. |
| `.\build.ps1 -Target portable -SkipApp -Fast` | Build the DLL only. |
| `.\build.ps1 -Target portable` | Build `ShellThumbs.dll` and portable `ShellThumbs.exe`. |
| `.\build.ps1 -Target installer` | Build `ShellThumbs.dll`, `ShellThumbs.exe`, and `ShellThumbsSetup.exe`. |
| `.\build.ps1 -Target all` | Build both portable EXE and Windows installer (default). |
| `.\build.ps1 -Target all` | Build GitHub and Store targets. |
| `.\build.ps1 -Target all -PurgeAndRestart` | Build, then clear Explorer caches and restart Explorer. |

The `-PurgeAndRestart` option closes and restarts Explorer and clears its thumbnail and icon caches.

## 3. Repository Map

- `src\app\`: Win32 app entry point, main window, application state, and OS-facing services.
- `src\ui\`: management-app pages and reusable controls.
- `src\common\`: format catalog, COM identifiers, and shared preview infrastructure.
- `src\formats\`: parsers and renderers organized by supported format.
- `src\shell\`: Shell COM providers, registration entry points, and DLL infrastructure.
- `third_party\libwinui\`: libwinui Git submodule; other `third_party\` folders contain native dependencies.
- `Samples\` and `tests\samples\`: format sample files; `tests\` contains automated test code and the runner.
- `docs\`: architecture, build, format, and release documentation.
- `scripts\`: repository consistency and hygiene checks.

## 4. Run Checks

Run the full native regression suite from the repository root after building the DLL:

```cmd
tests\run_tests.bat
```

Run selected thumbnail/preview formats (extensions may include or omit the leading dot):

```cmd
tests\run_tests.bat svg md csv
```

The full suite also runs helper/app unit tests, source-code preview tests, and a blank-image check. Filtered runs skip source-code preview tests. There is no automated Explorer integration test yet, so manually test in File Explorer when a change affects shell registration or Explorer behavior.

Python 3 is required for these repository checks:

```powershell
python scripts\check_repo_hygiene.py
python scripts\check_format_sync.py --strict-docs
```

For format changes, add/update a representative sample, verify thumbnail and preview output, and keep `README.md`, `docs\FORMATS.md`, `docs\formats.json`, and the central registry synchronized.

## 5. Adding a Format

1. Add unique thumbnail/preview CLSIDs in `src\common\Guids.h`.
2. Implement the parser/renderer under `src\formats\<format>\`.
3. Register the format in `src\common\FormatRegistry.cpp` and update its app metadata in `src\app\state\FormatMeta.cpp`.
4. Add the source files to `ShellThumbs.vcxproj`.
5. Add or update a representative sample and run the targeted tests.
6. Update the format documentation and run `python scripts\check_format_sync.py --strict-docs`.

See [docs/ADD_NEW_FORMAT.md](docs/ADD_NEW_FORMAT.md) and [docs/FORMATS.md](docs/FORMATS.md) for the full format workflow.
