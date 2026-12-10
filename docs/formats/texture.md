# Textures (`.tga`, `.dds`)

Header: [`src/formats/texture/TextureRender.h`](../../src/formats/texture/TextureRender.h)  
Implementation: [`src/formats/texture/TextureRender.cpp`](../../src/formats/texture/TextureRender.cpp)

Decodes `.tga` (Targa) and `.dds` (DirectDraw Surface) game/3D texture formats.

## Parsing & Rendering Logic

1. **TGA Decoding**:
   - Supports uncompressed and RLE-compressed 8/16/24/32-bit Targa images.
2. **DDS Decoding**:
   - Parses `DDS_HEADER` / `DDS_HEADER_DXT10` and decodes uncompressed RGBA/BGRA as well as block-compressed BC1 (DXT1), BC2 (DXT3), and BC3 (DXT5) mip-level 0 surfaces.
3. **Rendering**:
   - Outputs a `32bpp` `HBITMAP` for thumbnails or paints aspect-fitted into `hwnd`.

## Entry Points

| Function | Purpose |
| --- | --- |
| `RenderTextureStreamToBitmap` / `RenderTextureToBitmap` | Decodes `.tga`/`.dds` into an `HBITMAP`. |
| `RenderTextureStreamToWindow` / `RenderTextureToWindow` | Displays `.tga`/`.dds` in `hwnd`. |
