# G-Code (`.gcode`, `.bgcode`, `.nc`, `.tap`, `.gco`, `.ngc`)

Header: [`src/formats/gcode/GcodeRender.h`](../../src/formats/gcode/GcodeRender.h)  
Implementation: [`src/formats/gcode/GcodeRender.cpp`](../../src/formats/gcode/GcodeRender.cpp)

Renders 3D-printer and CNC G-code files into thumbnails and preview windows.

## Parsing & Rendering Logic

1. **Embedded Thumbnail Extraction**:
   - Checks for PrusaSlicer/OrcaSlicer/Cura `; thumbnail begin ... ; thumbnail end` Base64-encoded PNG blocks (decoded via `DecodeBase64` + WIC), as well as binary `.bgcode` thumbnail blocks.
2. **Toolpath Fallback**:
   - When no embedded thumbnail is present, parses `G0`/`G1` (`X`, `Y`, `Z`, `E`) toolpath coordinates and projects the 3D extrusion/cut path into 2D GDI lines.
3. **Rendering**:
   - Outputs a `32bpp` `HBITMAP` for thumbnails or paints into `hwnd` for preview panes.

## Entry Points

| Function | Purpose |
| --- | --- |
| `RenderGcodeStreamToBitmap` / `RenderGcodeToBitmap` | Extracts or rasterizes G-code into an `HBITMAP`. |
| `RenderGcodeStreamToWindow` / `RenderGcodeToWindow` | Displays the G-code preview in `hwnd`. |
