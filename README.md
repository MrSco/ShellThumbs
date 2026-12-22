<p align="center">
  <img src="src/assets/logo_150x150.png" alt="ShellThumbs Logo" width="96" height="96">
</p>

<h1 align="center">ShellThumbs</h1>

<p align="center">
  <strong>Native File Explorer thumbnails and interactive previews for 172 formats.</strong><br>
  Zero background services, hardware-accelerated DirectX rendering, one lightweight app.
</p>

<p align="center">
  An enhanced fork of <a href="https://github.com/jishnu-kv/ShellThumbs"><b>jishnu-kv/ShellThumbs</b></a> by Jishnu Jithu, who made the app and nearly all of its formats.<br>
  <a href="#what-this-fork-changes">What this fork changes</a>
</p>

<p align="center">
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

## What this fork changes

![Thumbnails from the original and from this fork](src/assets/preview/enhanced.png)

| | Original 1.0 | This fork |
| --- | --- | --- |
| **3MF** (Bambu Studio, OrcaSlicer, PrusaSlicer) | Not supported | Thumbnails and turnable previews, with part colours, plates and beam lattices |
| **GLB, glTF, FBX** | Plain grey shapes | With their colours and pictures |
| **PLY, OBJ, 3MF** | Plain grey shapes | With their colours |
| **STEP assemblies** | Every part drawn at its own origin, in grey | Every part in its place, in its own colour and unit; extruded, revolved and offset surfaces |
| **STL, 3MF, GLB, glTF, FBX, OBJ, PLY, STEP pane** | Turn, pan, zoom | The same, plus size in mm and triangle count, and it loads without holding up the window |
| **Preview sandbox** | Whatever the file manager gives it: File Explorer's low-integrity host, none in some others | Always low integrity, in a preview host of its own |
| **Damaged and hostile files** | Several readers could be made to read or write outside their memory, hang, or use up all memory | Fixed; every one has a test. See [SECURITY.md](SECURITY.md) |
| **Markdown previews** | Could load pictures from any path or address | Pictures by relative path only: no servers, drives or web addresses |

Everything else is the original's: the app, the other formats, the settings.

<table>
  <tr>
    <td width="25%"><h3>172</h3>primary formats<br><sub>3D, CAD, RAW, Vector, CNC &amp; Docs</sub></td>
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

ShellThumbs supports **172 primary formats** and **636 programming language code & script extensions** (see [docs/FORMATS.md](docs/FORMATS.md) for the complete coverage matrix):

### 1. 3D Meshes & Scene Formats
- `.obj`, `.fbx`, `.glb`, `.gltf`, `.stl`, `.3mf`, `.ply`, `.dae`, `.usd`, `.usdz`, `.3ds`, `.skp`, `.max`, `.blend`, `.c4d`, `.3dm`, `.amf`, `.flt`, `.ms3d`, `.wrl`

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

Download one of these from the [latest release](https://github.com/MrSco/ShellThumbs/releases/latest):

- **`ShellThumbsSetup.exe`**: the installer, with a Start menu entry and an uninstaller
- **`ShellThumbs.exe`**: the same program without an installer. Keep it where you want it, and use its uninstall button before you delete it

Start ShellThumbs and switch on the formats you want. It works for you only and needs no administrator rights. File managers that were open may need a restart.

The files are not code-signed, so Windows SmartScreen may warn about an unknown publisher. `SHA256SUMS.txt` has their checksums. You can also [build it yourself](docs/BUILD_GUIDE.md).

The original's installers, its WinGet package and its website are at [jishnu-kv/ShellThumbs](https://github.com/jishnu-kv/ShellThumbs); they do not contain these changes. Both use the same registration, so use one or the other.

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
- **Original project**: [jishnu-kv/ShellThumbs](https://github.com/jishnu-kv/ShellThumbs), where you can also [support its author](https://ko-fi.com/jishnu_jithu)
- **3D module**: based on [LuckyBelly/model-preview](https://github.com/LuckyBelly/model-preview) (MIT), with cgltf and ufbx. See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)
- **Architecture**: See [Architecture Overview](docs/ARCHITECTURE.md)
