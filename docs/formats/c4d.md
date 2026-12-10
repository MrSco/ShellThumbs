# Cinema 4D (`.c4d`)

Header: [`src/formats/c4d/C4dRender.h`](../../src/formats/c4d/C4dRender.h)  
Implementation: [`src/formats/c4d/C4dRender.cpp`](../../src/formats/c4d/C4dRender.cpp)

Extracts and renders embedded preview images from Maxon Cinema 4D `.c4d` project files.

## Parsing & Rendering Logic

1. **Embedded Image Extraction (`ExtractC4dImage`)**:
   - Scans the `.c4d` binary stream for embedded PNG, JPEG, or BMP preview signatures stored by Cinema 4D when saving projects.
2. **WIC Decoding & Scaling (`DecodeWicImage`)**:
   - Loads the extracted image bytes into an `IWICStream` and decodes frame 0 via `IWICBitmapDecoder`.
   - If the image exceeds `(reqWidth, reqHeight)`, downscales it with `IWICBitmapScaler` (`WICBitmapInterpolationModeFant`) while preserving aspect ratio.
   - Converts to `GUID_WICPixelFormat32bppBGRA` and copies pixels into a top-down 32-bit `HBITMAP`.
3. **Preview Window**:
   - Renders the decoded `HBITMAP` into `hwnd` for Explorer's preview pane.

## Entry Points

| Function | Purpose |
| --- | --- |
| `RenderC4dToBitmap` | Reads `filePath` and renders the embedded preview into an `HBITMAP`. |
| `RenderC4dStreamToBitmap` | Reads `stream` and renders the embedded preview into an `HBITMAP`. |
| `RenderC4dToWindow` | Displays the `.c4d` preview from `filePath` in `hwnd`. |
| `RenderC4dStreamToWindow` | Displays the `.c4d` preview from `stream` in `hwnd`. |
