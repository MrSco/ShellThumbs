# Revit Family / Project (`.rfa`, `.rvt`, `.rte`, `.rft`)

Header: [`src/formats/rfa/RfaRender.h`](../../src/formats/rfa/RfaRender.h)  
Implementation: [`src/formats/rfa/RfaRender.cpp`](../../src/formats/rfa/RfaRender.cpp)

Extracts and renders embedded PNG preview thumbnails from Autodesk Revit OLE compound files.

## Parsing & Rendering Logic

1. **PNG Signature & Chunk Scan (`ExtractRfaThumbnail`)**:
   - Scans the binary stream for the PNG signature (`\x89PNG\r\n\x1a\n`).
   - Validates 4-letter ASCII chunk tags and `IDAT` presence through `IEND`, extracting the embedded PNG buffer.
2. **WIC Decoding**:
   - Decodes the extracted PNG via WIC into an `HBITMAP` or paints it into `hwnd`.

## Entry Points

| Function | Purpose |
| --- | --- |
| `RenderRfaStreamToBitmap` / `RenderRfaToBitmap` | Extracts and decodes the Revit thumbnail to `HBITMAP`. |
| `RenderRfaStreamToWindow` / `RenderRfaToWindow` | Displays the Revit preview in `hwnd`. |
