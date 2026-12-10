# Model3D (`.obj`, `.fbx`, `.glb`, `.gltf`, `.stl`, `.ply`, `.dae`, `.3ds`, `.usd`, `.usdz`)

Header: [`src/formats/model3d/Model3DRender.h`](../../src/formats/model3d/Model3DRender.h)  
Implementation: [`src/formats/model3d/Model3DRender.cpp`](../../src/formats/model3d/Model3DRender.cpp)

Core Direct3D 11 3D mesh parser and renderer, used both directly for standard 3D formats and as the shared backend for `amf`, `flt`, `ms3d`, `rhino3dm`, `step`, and `wrl`.

## Parsing & Rendering Logic

1. **Format Parsers**:
   - Hand-crafted native parsers for `.obj`, `.stl` (ASCII & binary), `.ply`, `.glb`/`.gltf`, `.fbx`, `.dae` (Collada), `.3ds`, and `.usd`/`.usdz` (using `puff.h` for deflate decompression where needed).
   - Populates `MeshData` (`vertices`, `indices`, `bMin`/`bMax` bounding box).
2. **Direct3D 11 Pipeline**:
   - Compiles/loads `MeshVS.h` and `MeshPS.h` shaders with a `ConstantBufferData` (`worldViewProj`, `world`, `lightDir`, `cameraPos`, `baseColor`).
   - **Thumbnails**: Renders offscreen to a D3D11 texture and copies out a `32bpp` `HBITMAP`.
   - **Preview Window**: Hosts an interactive Win32 D3D11 viewport with mouse orbit, pan, and zoom.

## Entry Points

| Function | Purpose |
| --- | --- |
| `RenderModel3DToBitmap` / `RenderModel3DStreamToBitmap` | Parses and rasterizes a 3D model into an `HBITMAP`. |
| `RenderModel3DToWindow` / `RenderModel3DStreamToWindow` | Hosts an interactive D3D11 3D viewport in `hwnd`. |
