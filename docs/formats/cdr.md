# CorelDRAW (`.cdr`)

Header: [`src/formats/cdr/CdrRender.h`](../../src/formats/cdr/CdrRender.h)  
Implementation: [`src/formats/cdr/CdrRender.cpp`](../../src/formats/cdr/CdrRender.cpp)

Extracts and renders embedded preview thumbnails from CorelDRAW `.cdr` files (both legacy RIFF-based and modern ZIP-based `.cdr` containers).

## Parsing & Rendering Logic

1. **Container Handling**:
   - Supports modern ZIP-packaged `.cdr` files (X4+) as well as legacy RIFF `CDR` binary files.
   - Extracts embedded preview images (`metadata/thumbnails/thumbnail.png`, `previews/thumbnail.png`, or RIFF `disp`/`BMP`/`PNG` chunks), using `puff.h` for deflate decompression when needed.
2. **WIC Decoding & Scaling (`DecodeWicImage`)**:
   - Decodes the extracted preview image via `IWICImagingFactory`, downscales with `WICBitmapInterpolationModeFant` if larger than `(reqWidth, reqHeight)`, and outputs a `32bppBGRA` `HBITMAP`.
3. **Preview Window**:
   - Renders the decoded preview into `hwnd` for Explorer's preview pane.

## Entry Points

| Function | Purpose |
| --- | --- |
| `RenderCdrToBitmap` | Reads `filePath` and renders the `.cdr` preview into an `HBITMAP`. |
| `RenderCdrStreamToBitmap` | Reads `stream` and renders the `.cdr` preview into an `HBITMAP`. |
| `RenderCdrToWindow` | Displays the `.cdr` preview from `filePath` in `hwnd`. |
| `RenderCdrStreamToWindow` | Displays the `.cdr` preview from `stream` in `hwnd`. |
