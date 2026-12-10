# WinGet (Windows Package Manager) Submission Guide

This directory contains validated Windows Package Manager manifest files for **ShellThumbs** (`winget/`).

## Manifest Files

- **`JishnuJithu.ShellThumbs.yaml`**: Version declaration (`1.0.0.0`).
- **`JishnuJithu.ShellThumbs.installer.yaml`**: Architecture (`x64`), installer details, URL, and SHA-256 hash.
- **`JishnuJithu.ShellThumbs.locale.en-US.yaml`**: Package metadata, developer name, description, tags, and MIT license.

## 1. Community Repository (`microsoft/winget-pkgs` — Free Open-Source Release)

To distribute the free GitHub release via WinGet (`winget install JishnuJithu.ShellThumbs`):

1. Build the GitHub release binary:
   ```powershell
   .\build.ps1 -Target github
   ```
2. Publish a release on GitHub (`https://github.com/jishnu-kv/ShellThumbs/releases`) and attach `release/ShellThumbsSetup.exe` (installer) and `release/ShellThumbs.exe` (portable).
3. Update the installer URL and SHA-256 hash in `winget/JishnuJithu.ShellThumbs.installer.yaml`.
4. Validate the manifest:
   ```powershell
   winget validate --manifest winget
   ```
5. Submit to `microsoft/winget-pkgs` via `wingetcreate` or a pull request:
   ```powershell
   wingetcreate submit --token <GITHUB_PAT>
   ```

## 2. Microsoft Store Source (`msstore` — Paid Convenience Edition)

Because ShellThumbs is also listed on the Microsoft Store (Product ID: `9N7CGP28BHVZ`), Store users can install via:
```powershell
winget install 9N7CGP28BHVZ
```
