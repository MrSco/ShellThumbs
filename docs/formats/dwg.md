# DWG (AutoCAD Drawing)

Header: [`src/formats/dwg/DwgRender.h`](../../src/formats/dwg/DwgRender.h)  
Implementation: [`src/formats/dwg/DwgRender.cpp`](../../src/formats/dwg/DwgRender.cpp)

Extracts and renders embedded preview bitmaps from AutoCAD `.dwg` files.

## Parsing & Rendering Logic

1. **Preview Extraction**:
   - Parses the `.dwg` header/sentinel structure to locate the embedded preview section (BMP/DIB, WMF, or PNG).
2. **DIB Wrapping & WIC Decoding (`DecodeWicImage`)**:
   - When `.dwg` stores a raw `BITMAPINFOHEADER` without a `BITMAPFILEHEADER`, `DecodeWicImage` prepends a synthetic `BM` `BITMAPFILEHEADER` (computing `bfOffBits` from `biBitCount` and `biClrUsed`) so WIC can decode it directly.
   - Scales and converts to `32bppBGRA` `HBITMAP` for thumbnails, or paints aspect-fitted into `hwnd` for preview panes.

## Entry Points

| Function | Purpose |
| --- | --- |
| `RenderDwgToBitmap` / `RenderDwgStreamToBitmap` | Extracts and decodes the `.dwg` preview to `HBITMAP`. |
| `RenderDwgToWindow` / `RenderDwgStreamToWindow` | Displays the `.dwg` preview in `hwnd`. |
