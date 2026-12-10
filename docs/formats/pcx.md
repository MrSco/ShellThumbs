# PCX (PC Paintbrush)

Header: [`src/formats/pcx/PcxRender.h`](../../src/formats/pcx/PcxRender.h)  
Implementation: [`src/formats/pcx/PcxRender.cpp`](../../src/formats/pcx/PcxRender.cpp)

Decodes ZSoft `.pcx` raster images (1, 4, 8, and 24-bit RLE-compressed) into thumbnails and preview windows.

## Parsing & Rendering Logic

1. **Header Validation (`PcxHeader`)**:
   - Verifies `manufacturer == 10` and computes dimensions `(xMax - xMin + 1, yMax - yMin + 1)`.
2. **RLE Scanline Decoding (`DecodePcxToBitmapInternal`)**:
   - Decompresses PCX run-length encoded scanlines (`0xC0` count prefix) across `numPlanes * bytesPerLine`.
   - Resolves 16-color (`colormap`) or 256-color VGA palette (trailing `0x0C` marker) for indexed modes, orplanar RGB for 24-bit mode.
   - Outputs a `32bpp` `HBITMAP` or paints aspect-fitted into `hwnd`.

## Entry Points

| Function | Purpose |
| --- | --- |
| `RenderPcxStreamToBitmap` / `RenderPcxToBitmap` | Decodes `.pcx` into an `HBITMAP`. |
| `RenderPcxStreamToWindow` / `RenderPcxToWindow` | Displays `.pcx` in `hwnd`. |
