# SVG (Scalable Vector Graphics)

Header: [`src/formats/svg/SvgRender.h`](../../src/formats/svg/SvgRender.h)  
Implementation: [`src/formats/svg/SvgRender.cpp`](../../src/formats/svg/SvgRender.cpp)

Renders `.svg` vector graphics using Direct2D's `ID2D1SvgDocument`.

## Parsing & Rendering Logic

1. **Pre-Sanitization**:
   - Converts CSS `rgb()` / `rgba()` colors to `#RRGGBB` + `fill-opacity` / `stroke-opacity`.
   - Strips unsupported `<filter>` attributes before loading into `ID2D1SvgDocument` to ensure Direct2D compatibility.
2. **Direct2D Rendering**:
   - Renders the SVG into a Direct2D target (with configurable color/background mode from `HKCU\Software\ShellThumbs\Settings`) for `HBITMAP` thumbnails and `hwnd` preview windows.

## Entry Points

| Function | Purpose |
| --- | --- |
| `RenderSvgToBitmap` / `RenderSvgStreamToBitmap` | Sanitizes and renders `.svg` into an `HBITMAP`. |
| `RenderSvgToWindow` / `RenderSvgStreamToWindow` | Displays `.svg` in `hwnd`. |
