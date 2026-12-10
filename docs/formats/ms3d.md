# MilkShape 3D (`.ms3d`)

Header: [`src/formats/ms3d/Ms3dRender.h`](../../src/formats/ms3d/Ms3dRender.h)  
Implementation: [`src/formats/ms3d/Ms3dRender.cpp`](../../src/formats/ms3d/Ms3dRender.cpp)

Parses binary MilkShape 3D `.ms3d` mesh files and renders them via Direct3D 11.

## Parsing & Rendering Logic

1. **Binary Mesh Parsing (`ParseMs3d`)**:
   - Validates `Ms3dHeader` (`"MS3D000000"`, version `3` or `4`).
   - Reads `numVertices` `Ms3dVertexRaw` records and `numTriangles` `Ms3dTriangleRaw` records, populating `MeshData::vertices` and `MeshData::indices`.
2. **3D Rendering**:
   - Delegates `MeshData` to `Model3DRender` for Direct3D 11 thumbnail rasterization and interactive orbit/pan/zoom preview windows.

## Entry Points

| Function | Purpose |
| --- | --- |
| `RenderMs3dStreamToBitmap` / `RenderMs3dToBitmap` | Parses `.ms3d` and renders a 3D thumbnail `HBITMAP`. |
| `RenderMs3dStreamToWindow` / `RenderMs3dToWindow` | Hosts an interactive 3D preview in `hwnd`. |
