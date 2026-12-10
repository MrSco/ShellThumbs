# SolidWorks (`.sldprt`, `.sldasm`, `.slddrw`, `.sldlfp`)

Header: [`src/formats/solidworks/SolidWorksRender.h`](../../src/formats/solidworks/SolidWorksRender.h)  
Implementation: [`src/formats/solidworks/SolidWorksRender.cpp`](../../src/formats/solidworks/SolidWorksRender.cpp)

Extracts and renders embedded preview images from Dassault Systèmes SolidWorks OLE compound files.

## Parsing & Rendering Logic

1. **OLE / Binary Preview Extraction**:
   - Scans the SolidWorks compound document for embedded PNG or DIB/BMP preview streams.
2. **WIC Decoding**:
   - Decodes the extracted preview via WIC into a `32bpp` `HBITMAP` or paints it into `hwnd`.

## Entry Points

| Function | Purpose |
| --- | --- |
| `RenderSolidWorksStreamToBitmap` / `RenderSolidWorksToBitmap` | Extracts and decodes the SolidWorks thumbnail to `HBITMAP`. |
| `RenderSolidWorksStreamToWindow` / `RenderSolidWorksToWindow` | Displays the SolidWorks preview in `hwnd`. |
