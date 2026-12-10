# Camera RAW (`.cr2`, `.cr3`, `.nef`, `.arw`, `.dng`, `.orf`, `.rw2`, `.pef`, `.raf`, etc.)

Header: [`src/formats/raw/CameraRawRender.h`](../../src/formats/raw/CameraRawRender.h)  
Implementation: [`src/formats/raw/CameraRawRender.cpp`](../../src/formats/raw/CameraRawRender.cpp)

Extracts and renders embedded full-resolution JPEG previews from camera RAW files.

## Parsing & Rendering Logic

1. **Embedded JPEG Extraction**:
   - Scans TIFF/EXIF IFD tags (`StripOffsets`/`JpgFromRaw`) or ISOBMFF boxes (`.cr3`) to locate the largest embedded JPEG preview without decoding the full Bayer sensor mosaic.
2. **WIC Decoding & Orientation**:
   - Decodes the JPEG via WIC, applies EXIF orientation if present, and outputs a `32bpp` `HBITMAP` or paints aspect-fitted into `hwnd`.

## Entry Points

| Function | Purpose |
| --- | --- |
| `RenderCameraRawToBitmap` / `RenderCameraRawStreamToBitmap` | Extracts and decodes the RAW JPEG preview to `HBITMAP`. |
| `RenderCameraRawToWindow` / `RenderCameraRawStreamToWindow` | Displays the RAW preview in `hwnd`. |
