# Vector (`.ai`, `.eps`)

Header: [`src/formats/vector/VectorRender.h`](../../src/formats/vector/VectorRender.h)  
Implementation: [`src/formats/vector/VectorRender.cpp`](../../src/formats/vector/VectorRender.cpp)

Renders Adobe Illustrator (`.ai`) and Encapsulated PostScript (`.eps`) files.

## Parsing & Rendering Logic

1. **`.ai` (PDF-Compatible Stream)**:
   - Modern `.ai` files embed a PDF stream; `VectorRender` delegates PDF-backed `.ai` files to `Windows.Data.Pdf` (via `PdfRender`) or extracts embedded XMP/TIFF previews.
2. **`.eps` (PostScript / DOS EPS)**:
   - Extracts embedded TIFF/WMF previews from DOS EPS binary headers (`0xC5D0D3C6`) or parses PostScript vector/preview blocks.
3. **Rendering**:
   - Outputs a `32bpp` `HBITMAP` for thumbnails or paints into `hwnd` for preview panes.

## Entry Points

| Function | Purpose |
| --- | --- |
| `RenderVectorStreamToBitmap` / `RenderVectorToBitmap` | Renders `.ai`/`.eps` into an `HBITMAP`. |
| `RenderVectorStreamToWindow` / `RenderVectorToWindow` | Displays `.ai`/`.eps` in `hwnd`. |
