# Blender (`.blend`)

Header: [`src/formats/blend/BlendRender.h`](../../src/formats/blend/BlendRender.h)  
Implementation: [`src/formats/blend/BlendRender.cpp`](../../src/formats/blend/BlendRender.cpp)

Extracts and renders embedded scene thumbnails from Blender `.blend` files.

## Parsing & Rendering Logic

1. **Stream Reading & Decompression**:
   - Reads up to 16 MB from `IStream*` (`ReadStreamBytes`).
   - Supports uncompressed `.blend` files (`BLENDER` magic), gzip-compressed `.blend` files (decompressed via `puff.h`), and Zstandard-compressed `.blend` files (Blender 3.0+, decompressed via `zstd`).
2. **TEST Block Extraction**:
   - Scans the `.blend` DNA/block stream for the `TEST` block, which stores Blender's embedded RGBA preview thumbnail (width, height, and raw 32-bit pixel data).
   - Also supports PNG-encoded thumbnail payloads via `DecodePngToHBitmap` (WIC `32bppPBGRA`).
3. **Rendering**:
   - Scales the extracted thumbnail to the requested `(width, height)` for `RenderBlendToBitmap`, or paints it aspect-fitted into `hwnd` for `RenderBlendToWindow`.

## Entry Points

| Function | Purpose |
| --- | --- |
| `RenderBlendToBitmap` | Extracts the embedded `.blend` thumbnail from `stream` into an `HBITMAP`. |
| `RenderBlendToWindow` | Renders the extracted `.blend` thumbnail into `hwnd` within `rc`. |
