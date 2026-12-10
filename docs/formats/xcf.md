# GIMP (`.xcf`)

Header: [`src/formats/xcf/XcfRender.h`](../../src/formats/xcf/XcfRender.h)  
Implementation: [`src/formats/xcf/XcfRender.cpp`](../../src/formats/xcf/XcfRender.cpp)

Parses and composites GIMP `.xcf` layered image files.

## Parsing & Rendering Logic

1. **XCF Header & Layer Hierarchy**:
   - Validates `gimp xcf ` magic, reads canvas `(width, height)`, color mode (RGB/Grayscale/Indexed), and layer pointers.
2. **Tile Decompression & Compositing**:
   - Decodes RLE-compressed or uncompressed `64x64` pixel tiles per visible layer and alpha-composites them into a `32bpp` `HBITMAP` or paints into `hwnd`.

## Entry Points

| Function | Purpose |
| --- | --- |
| `RenderXcfStreamToBitmap` / `RenderXcfToBitmap` | Composites `.xcf` layers into an `HBITMAP`. |
| `RenderXcfStreamToWindow` / `RenderXcfToWindow` | Displays the composited `.xcf` image in `hwnd`. |
