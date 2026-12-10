# HEIC / HEIF (High Efficiency Image Format)

Header: [`src/formats/heic/HeicRender.h`](../../src/formats/heic/HeicRender.h)  
Implementation: [`src/formats/heic/HeicRender.cpp`](../../src/formats/heic/HeicRender.cpp)

Renders `.heic` / `.heif` metadata cards and previews.

## Parsing & Rendering Logic

1. **ISOBMFF `ispe` Box Inspection (`RenderHeicCard`)**:
   - Scans the HEIF/ISOBMFF container for the `ispe` (Image Spatial Extents) box to extract original image dimensions `(origW, origH)`.
2. **Rendering**:
   - Renders a styled HEIC/HEIF preview card (showing format badge and dimensions) into a `32bpp` `HBITMAP` or paints it into `hwnd`.

## Entry Points

| Function | Purpose |
| --- | --- |
| `RenderHeicStreamToBitmap` / `RenderHeicToBitmap` | Renders a `.heic`/`.heif` thumbnail `HBITMAP`. |
| `RenderHeicStreamToWindow` / `RenderHeicToWindow` | Displays the `.heic`/`.heif` preview in `hwnd`. |
