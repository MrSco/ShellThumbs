# APNG (Animated Portable Network Graphics)

Header: [`src/formats/apng/ApngRender.h`](../../src/formats/apng/ApngRender.h)  
Implementation: [`src/formats/apng/ApngRender.cpp`](../../src/formats/apng/ApngRender.cpp)

Renders `.apng` animated PNG files into static thumbnails and animated Win32 preview windows.

## Parsing & Rendering Logic

1. **Thumbnail Generation**:
   - Uses Windows Imaging Component (`IWICImagingFactory`) to decode the primary frame (frame 0) from the file or `IStream*`.
   - Scales to the requested `(width, height)` preserving aspect ratio and converts to `32bppPBGRA` / `32bppBGRA` `HBITMAP`.
2. **Animated Preview Window**:
   - Registers `ShellThumbsApngPreviewWindowClass` and maintains an `ApngPreviewState` with a `std::vector<ApngFrame>` (each holding an `HBITMAP`, `delayMs`, `width`, and `height`) and a theme-aware background brush (`AppsUseLightTheme`).
   - Parses APNG `acTL` / `fcTL` / `fdAT` chunks to composite each animation frame with its per-frame delay.
   - Drives playback via a Win32 timer (`SetTimer`) and paints frames double-buffered (`PaintApngState`) with `HALFTONE` `StretchBlt` aspect-fitting.

## Entry Points

| Function | Purpose |
| --- | --- |
| `RenderApngToBitmap` | Decodes the first frame from `filePath` into an `HBITMAP`. |
| `RenderApngStreamToBitmap` | Decodes the first frame from `stream` into an `HBITMAP`. |
| `RenderApngToWindow` | Creates/attaches the animated APNG preview player inside `hwnd`. |
