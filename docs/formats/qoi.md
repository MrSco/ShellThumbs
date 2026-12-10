# QOI (Quite OK Image)

Header: [`src/formats/qoi/QoiRender.h`](../../src/formats/qoi/QoiRender.h)  
Implementation: [`src/formats/qoi/QoiRender.cpp`](../../src/formats/qoi/QoiRender.cpp)

Decodes lossless `.qoi` images using a zero-dependency native decoder.

## Parsing & Rendering Logic

1. **QOI Stream Decoding (`DecodeQoiBuffer`)**:
   - Validates the `qoif` 14-byte header (`width`, `height`, `channels` 3 or 4).
   - Decodes `QOI_OP_RGB` (`0xFE`), `QOI_OP_RGBA` (`0xFF`), `QOI_OP_INDEX`, `QOI_OP_DIFF`, `QOI_OP_LUMA`, and `QOI_OP_RUN` opcodes using the 64-entry running pixel hash table.
   - Outputs `32bpp` BGRA pixels into an `HBITMAP` or paints aspect-fitted into `hwnd`.

## Entry Points

| Function | Purpose |
| --- | --- |
| `RenderQoiStreamToBitmap` / `RenderQoiToBitmap` | Decodes `.qoi` into an `HBITMAP`. |
| `RenderQoiStreamToWindow` / `RenderQoiToWindow` | Displays `.qoi` in `hwnd`. |
