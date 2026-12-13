<p align="center">
  <img src="src/assets/logo_150x150.png" alt="ShellThumbs Logo" width="96" height="96">
</p>

<h1 align="center">ShellThumbs</h1>

<p align="center">
  <strong>Native File Explorer thumbnails and interactive previews for 171+ formats.</strong><br>
  Zero background services, hardware-accelerated DirectX rendering, one lightweight app.
</p>

<p align="center">
  <a href="https://github.com/jishnu-kv/ShellThumbs/releases"><img src="https://img.shields.io/github/v/release/jishnu-kv/ShellThumbs?label=version&color=46ab8b" alt="Latest Release"></a>
  <a href="https://github.com/jishnu-kv/ShellThumbs/stargazers"><img src="https://img.shields.io/github/stars/jishnu-kv/ShellThumbs?style=flat&label=stars&color=46ab8b" alt="GitHub Stars"></a>
  <img src="https://img.shields.io/badge/Windows-10%20%7C%2011_(x64)-0078D6.svg?style=flat" alt="Platform">
  <a href="LICENSE"><img src="https://img.shields.io/badge/License-MIT-green.svg?style=flat" alt="License"></a>
</p>

<p>
  <img src="src/assets/main_ui.png" alt="ShellThumbs Management App UI" width="860">
</p>

<p align="center">
  <video src="src/assets/preview/ShellThumbs_Promo.mp4" controls width="860">
    <a href="src/assets/preview/ShellThumbs_Promo.mp4">Watch ShellThumbs Promo Video</a>
  </video>
</p>

### Download

| | x64 |
| --- | --- |
| **Installer** | [ShellThumbsSetup.exe](https://github.com/jishnu-kv/ShellThumbs/releases/latest/download/ShellThumbsSetup.exe) |
| **Portable** | [ShellThumbs.exe](https://github.com/jishnu-kv/ShellThumbs/releases/latest/download/ShellThumbs.exe) |

[Website](https://shellthumbs.github.io/) · [All releases](https://github.com/jishnu-kv/ShellThumbs/releases) · [WinGet](#option-1-windows-installer--winget-free--open-source) · [Supported Formats](docs/FORMATS.md)

<table>
  <tr>
    <td width="25%"><h3>171</h3>primary formats<br><sub>3D, CAD, RAW, Vector, CNC &amp; Docs</sub></td>
    <td width="25%"><h3>636</h3>code extensions<br><sub>syntax-highlighted previews</sub></td>
    <td width="25%"><h3>DirectX</h3>GPU rendering<br><sub>Direct3D 11 &amp; Direct2D / DirectWrite</sub></td>
    <td width="25%"><h3>0</h3>background services<br><sub>or telemetry — 100% open source</sub></td>
  </tr>
</table>

---

## Why ShellThumbs

- **Instant Explorer Integration**: Registers native `IThumbnailProvider` and `IPreviewHandler` COM extensions directly in Windows File Explorer (`HKCU`), with one-click install, uninstall, and conflict detection.
- **Hardware-Accelerated Viewers**: Interactive Direct3D 11 orbit/pan/zoom for 3D & CAD models, Direct2D/DirectWrite for SVG, PDF, Markdown, CSV, and code, plus embedded media & RAW extractors.
- **Safe Surrogate Isolation**: Preview handlers run inside Windows' `prevhost.exe` surrogate process, keeping File Explorer stable.
- **Native Fluent UI**: Built in C++23 with Per-Monitor V2 DPI awareness, Mica backdrop, real-time format search, per-category file size limits, and SHA-256 verified auto-updates.

---

## Supported Formats

ShellThumbs supports **171 primary formats** and **636 programming language code & script extensions** (see [docs/FORMATS.md](docs/FORMATS.md) for the complete coverage matrix):

### 1. 3D Meshes & Scene Formats
- `.obj`, `.fbx`, `.glb`, `.gltf`, `.stl`, `.ply`, `.dae`, `.usd`, `.usdz`, `.3ds`, `.skp`, `.max`, `.blend`, `.c4d`, `.3dm`, `.amf`, `.flt`, `.ms3d`, `.wrl`

### 2. CAD & Engineering Formats
- `.step`, `.stp`, `.iges`, `.igs`, `.dwg`, `.dxf`, `.dwf`, `.dwt`, `.sldprt`, `.sldasm`, `.slddrw`, `.sldlfp`, `.ipt`, `.iam`, `.idw`, `.ipn`, `.par`, `.psm`, `.asm`, `.dft`, `.catpart`, `.catproduct`, `.catdrawing`, `.f3d`, `.fcstd`, `.rvt`, `.rfa`, `.rte`, `.rft`

### 3. Design, Vectors & Digital Artwork
- `.svg`, `.psd`, `.psb`, `.ai`, `.eps`, `.indd`, `.idml`, `.cdr`, `.kra`, `.xcf`, `.procreate`, `.afdesign`, `.afphoto`, `.afpub`, `.clip`, `.pdn`, `.sbsar`

### 4. CNC, CAM & 3D Printing
- `.gcode`, `.gco`, `.bgcode`, `.nc`, `.tap`, `.ngc`, `.ufp`, `.sl1`, `.sl1s`, `.makerbot`, `.ctb`, `.cbddlp`, `.photon`, `.pwmx`, `.pwma`, `.pws`, `.goo`, `.lbrn`, `.lbrn2`, `.crv`, `.crv3d`

### 5. Camera RAW Photography & Textures
- `.cr2`, `.cr3`, `.nef`, `.arw`, `.dng`, `.orf`, `.rw2`, `.pef`, `.raf`, `.crw`, `.srw`, `.3fr`, `.iiq`, `.x3f`, `.mrw`, `.kdc`, `.dcr`, `.erf`, `.mef`, `.mos`, `.nrw`, `.sr2`, `.srf`, `.rwl`, `.gpr`, `.fff`, `.dds`, `.tga`, `.hdr`, `.exr`

### 6. Media, Office, Documents, Typography & Code
- `.png`, `.heic`, `.heif`, `.gif`, `.apng`, `.cur`, `.qoi`, `.pcx`, `.wbmp`, `.pdf`, `.epub`, `.cbz`, `.docx`, `.xlsx`, `.pptx`, `.ppt`, `.dotx`, `.xltx`, `.potx`, `.vsdx`, `.vsdm`, `.xps`, `.oxps`, `.odt`, `.ods`, `.odp`, `.odg`, `.ott`, `.ots`, `.otp`, `.otg`, `.ora`, `.xmind`, `.sketch`, `.fig`, `.xd`, `.pages`, `.numbers`, `.key`, `.lxf`, `.tilt`, `.wfp`, `.ttf`, `.otf`, `.csv`, `.tsv`, `.md`, `.markdown`, `.mdown`, `.mkd`, `.mkdn`, `.mdwn`, `.mdtxt`, `.mdtext`, `.rmd`, plus **636 developer code & script extensions**.

---

## Installation

Both downloads include the full feature set and built-in SHA-256 verified updates:

### Option 1: Windows Installer / WinGet (Free & Open Source)
- **Installer (`ShellThumbsSetup.exe`)**: Adds Start Menu & Settings › Apps entries, lets you choose **Install for me only** (no admin required) or **All users**, and supports custom install paths.
- **Portable (`ShellThumbs.exe`)**: Single standalone executable that runs from any folder.

Or install via WinGet:
```cmd
winget install JishnuJithu.ShellThumbs
```

### Option 2: Supporter Edition (Polar.sh)
- **Polar.sh Supporter Edition**: Support ongoing development via [Polar.sh Checkout](https://buy.polar.sh/polar_cl_j7TlSVBLPiAIuE7qIjNquNUqzLUtsw6nAe4tp2HxrMk) (`$9.99` one-time, identical feature set; manage downloads in the [Customer Portal](https://polar.sh/shellthumbs/portal)).

### Option 3: Build from Source
See the [Build Guide](docs/BUILD_GUIDE.md) and [Contributing Guide](CONTRIBUTING.md).

---

## File Explorer Comparison

| Without ShellThumbs | With ShellThumbs |
| :--- | :--- |
| ![Without ShellThumbs](src/assets/preview/without_shellthumbs.png) | ![With ShellThumbs](src/assets/preview/with_shellthumbs.png) |

---

## Screenshots

| Formats | Customizations |
| :--- | :--- |
| ![Formats](src/assets/UI/formats.png) | ![Customizations](src/assets/UI/customizations.png) |
| **File Size Limits** | **Diagnostics & Tester** |
| ![File Size Limits](src/assets/UI/file-limits.png) | ![Diagnostics & Tester](src/assets/UI/diagnostics.png) |

<p>
  <img src="src/assets/UI/settings.png" alt="ShellThumbs Settings" width="760">
</p>

---

## Building & Development

All builds are managed through the unified `build.ps1` script:

```powershell
# Build portable EXE only (ShellThumbs.exe)
.\build.ps1 -Target portable

# Build Windows installer (ShellThumbsSetup.exe)
.\build.ps1 -Target installer

# Build both portable EXE and installer (default)
.\build.ps1 -Target all

# Build, purge Explorer thumbnail/icon cache, and restart Explorer
.\build.ps1 -Target all -PurgeAndRestart

# Run automated thumbnail & preview tests
tests\run_tests.bat
```

---

## License & Community

- **License**: MIT License. See [LICENSE](LICENSE) for details.
- **Issue Tracker**: [GitHub Issues](https://github.com/jishnu-kv/ShellThumbs/issues)
- **Architecture**: See [Architecture Overview](docs/ARCHITECTURE.md)
- **WinGet Guide**: See [WinGet Guide](docs/WINGET_GUIDE.md)
