# Substance Archive (`.sbsar`)

Header: [`src/formats/sbsar/SbsarRender.h`](../../src/formats/sbsar/SbsarRender.h)  
Implementation: [`src/formats/sbsar/SbsarRender.cpp`](../../src/formats/sbsar/SbsarRender.cpp)

Extracts and renders embedded material preview icons from Adobe Substance `.sbsar` archives.

## Parsing & Rendering Logic

1. **Archive Inspection**:
   - Opens the `.sbsar` container and locates the embedded PNG/JPEG material preview icon.
2. **WIC Decoding**:
   - Decodes the preview image via WIC into a `32bpp` `HBITMAP` or paints it into `hwnd`.

## Entry Points

| Function | Purpose |
| --- | --- |
| `RenderSbsarStreamToBitmap` / `RenderSbsarToBitmap` | Extracts and decodes the `.sbsar` preview to `HBITMAP`. |
| `RenderSbsarStreamToWindow` / `RenderSbsarToWindow` | Displays the `.sbsar` preview in `hwnd`. |
