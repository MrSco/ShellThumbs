# DXF (Drawing Exchange Format)

Header: [`src/formats/dxf/DxfRender.h`](../../src/formats/dxf/DxfRender.h)  
Implementation: [`src/formats/dxf/DxfRender.cpp`](../../src/formats/dxf/DxfRender.cpp)

Parses ASCII `.dxf` CAD drawings and rasterizes 2D/projected vector geometry using GDI.

## Parsing & Rendering Logic

1. **Entity Parsing (`DxfEntity`)**:
   - Reads DXF group-code pairs from the `ENTITIES` section.
   - Supports `LINE`, `POLYLINE`/`LWPOLYLINE`, `CIRCLE`, `ARC`, `ELLIPSE`, and `SPLINE` entities, along with ACI color codes (`GetAciColorRef`).
2. **Bounds & Viewport Transform**:
   - Computes the 2D bounding box across all parsed entities and maps world coordinates to the target `(width, height)` or preview client rect with uniform aspect-preserving scaling.
3. **GDI Vector Rasterization**:
   - Draws entities with colored GDI pens onto a clean CAD paper background for both `HBITMAP` thumbnails and `hwnd` preview windows.

## Entry Points

| Function | Purpose |
| --- | --- |
| `RenderDxfToBitmap` / `RenderDxfStreamToBitmap` | Parses and rasterizes `.dxf` entities into an `HBITMAP`. |
| `RenderDxfToWindow` / `RenderDxfStreamToWindow` | Rasterizes `.dxf` entities into `hwnd`. |
