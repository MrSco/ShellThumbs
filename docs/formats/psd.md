# PSD / PSB (Adobe Photoshop)

Header: [`src/formats/psd/PsdRender.h`](../../src/formats/psd/PsdRender.h)  
Implementation: [`src/formats/psd/PsdRender.cpp`](../../src/formats/psd/PsdRender.cpp)

Renders Adobe Photoshop `.psd` and Large Document `.psb` files.

## Parsing & Rendering Logic

1. **Fast-Path Embedded JPEG Thumbnail (`ExtractPsdJpegThumbnail`)**:
   - Reads the Image Resources section for Photoshop 5.0+ Resource ID `1036` to extract the embedded JPEG thumbnail.
2. **Full Composite Fallback**:
   - When Resource `1036` is absent, parses the Image Data section (raw or PackBits RLE-compressed) across RGB/CMYK/Grayscale channels and composites into a `32bpp` `HBITMAP`.
3. **Preview Window**:
   - Renders the decoded composite aspect-fitted into `hwnd`.

## Entry Points

| Function | Purpose |
| --- | --- |
| `RenderPsdToBitmap` / `RenderPsdStreamToBitmap` | Extracts or composites `.psd`/`.psb` into an `HBITMAP`. |
| `RenderPsdToWindow` / `RenderPsdStreamToWindow` | Displays the `.psd`/`.psb` preview in `hwnd`. |
