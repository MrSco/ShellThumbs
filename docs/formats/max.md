# 3ds Max (`.max`)

Header: [`src/formats/max/MaxRender.h`](../../src/formats/max/MaxRender.h)  
Implementation: [`src/formats/max/MaxRender.cpp`](../../src/formats/max/MaxRender.cpp)

Extracts and renders embedded preview thumbnails from Autodesk 3ds Max `.max` OLE compound files.

## Parsing & Rendering Logic

1. **Embedded Thumbnail Extraction**:
   - Scans the `.max` OLE/binary container for embedded BMP/DIB, PNG, or JPEG preview streams.
2. **WIC Decoding & Theme-Aware Preview**:
   - Decodes the extracted image via `DecodeWicImage` into a `32bppBGRA` `HBITMAP`.
   - Uses `IsHostDarkMode()` to match the preview window background to Windows' light/dark theme.

## Entry Points

| Function | Purpose |
| --- | --- |
| `RenderMaxToBitmap` / `RenderMaxStreamToBitmap` | Extracts and decodes the `.max` thumbnail to `HBITMAP`. |
| `RenderMaxToWindow` / `RenderMaxStreamToWindow` | Displays the `.max` preview in `hwnd`. |
