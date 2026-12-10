# ArtMisc (Creative, CAD/CAM & Resin 3D Formats)

Header: [`src/formats/artmisc/ArtMiscRender.h`](../../src/formats/artmisc/ArtMiscRender.h)  
Implementation: [`src/formats/artmisc/ArtMiscRender.cpp`](../../src/formats/artmisc/ArtMiscRender.cpp)

Consolidated renderer for specialized creative, laser-cutting, resin-printing, and CNC formats that embed preview images or vector/slice payloads.

## Supported Format Families

| Family | Extensions | Extraction Logic |
| --- | --- | --- |
| **LightBurn** | `.lbrn`, `.lbrn2` | Parses XML `<Thumbnail>` (inner text or `Value`/`Source`/`data` attributes) and Base64-decodes the embedded PNG via `CryptStringToBinaryA`. Falls back to collecting `vx="..." vy="..."` vector coordinates if no thumbnail is embedded. |
| **Paint.NET** | `.pdn` | Extracts the embedded PNG/composite preview from the Paint.NET binary/XML header. |
| **Affinity** | `.afdesign`, `.afphoto`, `.afpub` | Scans for the embedded PNG preview chunk inside the Affinity container. |
| **Clip Studio Paint** | `.clip` | Extracts the embedded PNG thumbnail from the `.clip` SQLite/chunk container. |
| **Resin 3D Printers** | `.ctb`, `.cbddlp`, `.photon`, `.pwmx`, `.pwma`, `.pws`, `.goo` | Reads the binary header offsets to locate and decode the embedded RGB565 / RLE-compressed preview image. |
| **Vectric VCarve / Aspire** | `.crv`, `.crv3d` | Extracts the embedded preview bitmap/PNG from the Vectric project container. |

All decoded images are converted to `HBITMAP` via WIC for thumbnails or painted aspect-fitted into `hwnd` for preview panes.

## Entry Points

Each format family exposes four consistent entry points:
- `Render<Family>StreamToBitmap(IStream*, UINT width, UINT height, HBITMAP*)`
- `Render<Family>ToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP*)`
- `Render<Family>StreamToWindow(IStream*, HWND hwnd)`
- `Render<Family>ToWindow(const wchar_t* filePath, HWND hwnd)`
