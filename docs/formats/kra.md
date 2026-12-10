# Krita (`.kra`)

Header: [`src/formats/kra/KraRender.h`](../../src/formats/kra/KraRender.h)  
Implementation: [`src/formats/kra/KraRender.cpp`](../../src/formats/kra/KraRender.cpp)

Extracts and renders embedded composite/preview PNGs from Krita `.kra` ZIP archives.

## Parsing & Rendering Logic

1. **ZIP Archive Search (`ExtractKraImage`)**:
   - Reads the `.kra` ZIP central directory via `ReadZipCentralDirectory`.
   - For thumbnails (`preferPreview = false`), prioritizes `preview.png` and falls back to `mergedimage.png`.
   - For preview windows (`preferPreview = true`), prioritizes `mergedimage.png` (full-resolution composite) and falls back to `preview.png`, or any `.png` in the archive.
2. **WIC Decoding**:
   - Decodes the extracted PNG via `ShellThumbs::DecodeWicImage` into an `HBITMAP` or paints it into `hwnd`.

## Entry Points

| Function | Purpose |
| --- | --- |
| `RenderKraStreamToBitmap` / `RenderKraToBitmap` | Extracts and decodes the `.kra` thumbnail to `HBITMAP`. |
| `RenderKraStreamToWindow` / `RenderKraToWindow` | Displays the `.kra` preview in `hwnd`. |
