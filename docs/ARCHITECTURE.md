# ShellThumbs Architecture

ShellThumbs is an open-source Windows Shell extension suite for generating File Explorer thumbnails and previews without installing a background service.

```mermaid
flowchart TD
    Explorer["Windows File Explorer"]
    Explorer -->|"Thumbnails (In-Proc)"| DllHost["dllhost.exe (COM Thumbnail Host)"]
    Explorer -->|"Interactive Previews (Out-Of-Proc)"| PrevHost["prevhost.exe (COM Preview Host)"]
    DllHost --> Dll["ShellThumbs.dll (C++23 COM DLL)"]
    PrevHost --> Dll
    Dll --> D3D["Direct3D 11\n(3D Meshes, CAD: .obj, .fbx, .glb)"]
    Dll --> D2D["Direct2D / DirectWrite\n(SVG, Markdown, Fonts, Code)"]
    Dll --> WIC["WIC / Native Decoders\n(PSD, QOI, RAW)"]
```

## Key Architectural Principles

1. **Thumbnail Rendering**:
   Hardware-accelerated vertex processing renders 3D meshes, and Direct2D renders vector documents.
2. **Surrogate Process Isolation**:
   Preview handlers implement `IPreviewHandler` and register under an AppID of their own, `{7e3405d6-e76f-4876-a92f-fc40111e9e3c}`, so they get a `prevhost.exe` to themselves. Before it reads a file, that process drops to low integrity, whichever program started it (see [SECURITY.md](../SECURITY.md)).
3. **Self-Contained Management App (`ShellThumbs.exe`)**:
   Native C++23 Win32 Fluent UI (`libwinui`) application that embeds `ShellThumbs.dll` (`RCDATA 100` in `app.rc`), extracts it on demand to `%LOCALAPPDATA%\ShellThumbs\ShellThumbs.dll`, and manages per-user COM registration cleanly.
4. **Safe Per-Extension Registry Model**:
   Shell extensions are registered strictly under `HKCU\Software\Classes\<ext>\ShellEx` and `HKCU\Software\Classes\SystemFileAssociations\<ext>\ShellEx` — never under shared `UserChoice` ProgIDs (`AppX...`), preventing thumbnail hijacking across unrelated Windows file types.
5. **Format Dispatching Engine**:
   `src/common/FormatRegistry.cpp` manages unified dispatching across **172 uniquely registered format extensions** and **636 programming language & script extensions** (see [docs/FORMATS.md](FORMATS.md)).
