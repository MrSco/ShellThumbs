# Autodesk Inventor (`.ipt`, `.iam`, `.idw`, `.ipn`)

Header: [`src/formats/ipt/IptRender.h`](../../src/formats/ipt/IptRender.h)  
Implementation: [`src/formats/ipt/IptRender.cpp`](../../src/formats/ipt/IptRender.cpp)

Extracts and renders embedded PNG preview thumbnails from Autodesk Inventor OLE/binary files.

## Parsing & Rendering Logic

1. **PNG Signature & Chunk Scan (`ExtractIptThumbnail`)**:
   - Scans the binary stream for the PNG signature (`\x89PNG\r\n\x1a\n`).
   - Walks PNG chunks validating 4-letter ASCII chunk tags and tracking `IDAT` presence until `IEND` is reached, extracting the complete embedded PNG buffer.
2. **WIC Decoding**:
   - Decodes the extracted PNG via WIC into a `32bpp` `HBITMAP` for thumbnails or paints it into `hwnd` for preview panes.

## Entry Points

| Function | Purpose |
| --- | --- |
| `RenderIptStreamToBitmap` / `RenderIptToBitmap` | Extracts and decodes the Inventor thumbnail to `HBITMAP`. |
| `RenderIptStreamToWindow` / `RenderIptToWindow` | Displays the Inventor preview in `hwnd`. |
