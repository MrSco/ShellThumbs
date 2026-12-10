# CUR (Windows Cursor)

Header: [`src/formats/cur/CurRender.h`](../../src/formats/cur/CurRender.h)  
Implementation: [`src/formats/cur/CurRender.cpp`](../../src/formats/cur/CurRender.cpp)

Renders `.cur` Windows cursor files into thumbnails and preview windows.

## Parsing & Rendering Logic

1. **WIC Decoding (`DecodeCurFrameToBitmap`)**:
   - Uses `IWICImagingFactory` to decode the `.cur` frame.
   - If the cursor exceeds `(reqWidth, reqHeight)`, scales it down using `WICBitmapInterpolationModeHighQualityCubic` while preserving aspect ratio.
   - Converts to `GUID_WICPixelFormat32bppPBGRA` and copies pixels into a 32-bit `HBITMAP` with alpha preserved.
2. **Preview Window**:
   - Renders the decoded cursor centered and aspect-fitted inside `hwnd`.

## Entry Points

| Function | Purpose |
| --- | --- |
| `RenderCurToBitmap` / `RenderCurStreamToBitmap` | Decodes the `.cur` image into an `HBITMAP`. |
| `RenderCurToWindow` / `RenderCurStreamToWindow` | Displays the `.cur` image in `hwnd`. |
