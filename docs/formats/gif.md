# GIF (Graphics Interchange Format)

Header: [`src/formats/gif/GifRender.h`](../../src/formats/gif/GifRender.h)  
Implementation: [`src/formats/gif/GifRender.cpp`](../../src/formats/gif/GifRender.cpp)

Renders `.gif` images into static thumbnails and animated Win32 preview windows.

## Parsing & Rendering Logic

1. **WIC Frame Decoding**:
   - Uses `IWICImagingFactory` to decode frame 0 for thumbnails (`RenderGifToBitmap` / `RenderGifStreamToBitmap`).
   - For animated previews, decodes all frames into `GifPreviewState::frames` (`GifFrame` with `HBITMAP`, `delayMs`, `width`, `height`), honoring frame disposal and per-frame delay metadata.
2. **Animated Preview Window**:
   - Registers `ShellThumbsGifPreviewWindowClass`, advances `currentFrame` on a Win32 timer, and paints aspect-fitted frames into `hwnd`.

## Entry Points

| Function | Purpose |
| --- | --- |
| `RenderGifToBitmap` / `RenderGifStreamToBitmap` | Decodes frame 0 into an `HBITMAP`. |
| `RenderGifToWindow` | Hosts the animated GIF player inside `hwnd`. |
