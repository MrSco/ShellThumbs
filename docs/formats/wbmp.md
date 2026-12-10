# WBMP (Wireless Bitmap)

Header: [`src/formats/wbmp/WbmpRender.h`](../../src/formats/wbmp/WbmpRender.h)  
Implementation: [`src/formats/wbmp/WbmpRender.cpp`](../../src/formats/wbmp/WbmpRender.cpp)

Decodes 1-bit monochrome Wireless Application Protocol `.wbmp` images.

## Parsing & Rendering Logic

1. **Header & Multi-byte Integer Parsing**:
   - Validates `TypeField == 0` and `FixHeaderField == 0`, then reads variable-length `uintvar` `width` and `height`.
2. **1-Bit Pixel Unpacking**:
   - Unpacks MSB-first 1-bit-per-pixel rows into `32bpp` black-and-white pixels in an `HBITMAP` or paints aspect-fitted into `hwnd`.

## Entry Points

| Function | Purpose |
| --- | --- |
| `RenderWbmpStreamToBitmap` / `RenderWbmpToBitmap` | Decodes `.wbmp` into an `HBITMAP`. |
| `RenderWbmpStreamToWindow` / `RenderWbmpToWindow` | Displays `.wbmp` in `hwnd`. |
