# VRML / X3D (`.wrl`)

Header: [`src/formats/wrl/WrlRender.h`](../../src/formats/wrl/WrlRender.h)  
Implementation: [`src/formats/wrl/WrlRender.cpp`](../../src/formats/wrl/WrlRender.cpp)

Parses VRML 1.0/2.0 (`.wrl`) 3D scene files and renders them via Direct3D 11.

## Parsing & Rendering Logic

1. **VRML Geometry Parsing**:
   - Parses `Coordinate` / `Coordinate3` `point [ ... ]` vertex arrays and `IndexedFaceSet` `coordIndex [ ... ]` polygon indices (triangulating n-gons) into `MeshData`.
2. **3D Rendering**:
   - Delegates `MeshData` to `Model3DRender` for Direct3D 11 thumbnail rasterization and interactive orbit/pan/zoom preview windows.

## Entry Points

| Function | Purpose |
| --- | --- |
| `RenderWrlStreamToBitmap` / `RenderWrlToBitmap` | Parses `.wrl` and renders a 3D thumbnail `HBITMAP`. |
| `RenderWrlStreamToWindow` / `RenderWrlToWindow` | Hosts an interactive 3D preview in `hwnd`. |
