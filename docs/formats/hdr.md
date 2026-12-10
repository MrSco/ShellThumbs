# HDR / EXR (High Dynamic Range Images)

Header: [`src/formats/hdr/HdrRender.h`](../../src/formats/hdr/HdrRender.h)  
Implementation: [`src/formats/hdr/HdrRender.cpp`](../../src/formats/hdr/HdrRender.cpp)

Renders Radiance `.hdr` and OpenEXR `.exr` high-dynamic-range images with ACES filmic tone mapping.

## Parsing & Rendering Logic

1. **Decoding**:
   - `.hdr`: Decoded to linear float RGB via `stb_image` (`stbi_loadf_from_memory`).
   - `.exr`: Decoded to linear float RGBA via `tinyexr`.
2. **Tone Mapping & sRGB Conversion**:
   - Applies `ACESFilm(x)` per channel to compress HDR values into `[0, 1]`.
   - Applies `LinearTosRGB(val)` transfer function and packs into a `32bpp` `HBITMAP`.
3. **Preview Window**:
   - Paints the tone-mapped `HBITMAP` aspect-fitted into `hwnd`.

## Entry Points

| Function | Purpose |
| --- | --- |
| `RenderHdrStreamToBitmap` / `RenderHdrToBitmap` | Decodes and tone-maps `.hdr`/`.exr` into an `HBITMAP`. |
| `RenderHdrStreamToWindow` / `RenderHdrToWindow` | Displays the tone-mapped image in `hwnd`. |
