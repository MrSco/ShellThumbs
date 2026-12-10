# SketchUp (`.skp`)

Header: [`src/formats/skp/SkpRender.h`](../../src/formats/skp/SkpRender.h)  
Implementation: [`src/formats/skp/SkpRender.cpp`](../../src/formats/skp/SkpRender.cpp)

Extracts and renders embedded preview thumbnails from Trimble SketchUp `.skp` files.

## Parsing & Rendering Logic

1. **Embedded PNG/BMP Extraction**:
   - Scans the `.skp` binary stream for the embedded PNG or BMP scene thumbnail stored by SketchUp.
2. **WIC Decoding**:
   - Decodes the extracted image via WIC into a `32bpp` `HBITMAP` or paints it into `hwnd`.

## Entry Points

| Function | Purpose |
| --- | --- |
| `RenderSkpStreamToBitmap` / `RenderSkpToBitmap` | Extracts and decodes the `.skp` thumbnail to `HBITMAP`. |
| `RenderSkpStreamToWindow` / `RenderSkpToWindow` | Displays the `.skp` preview in `hwnd`. |
