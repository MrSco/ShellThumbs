# OpenFlight (`.flt`)

Header: [`src/formats/flt/FltRender.h`](../../src/formats/flt/FltRender.h)  
Implementation: [`src/formats/flt/FltRender.cpp`](../../src/formats/flt/FltRender.cpp)

Parses big-endian OpenFlight `.flt` 3D scene files and renders them via Direct3D 11.

## Parsing & Rendering Logic

1. **Header & Vertex Palette (`ParseFlt`)**:
   - Verifies OpenFlight Header opcode `1` (big-endian `uint16_t`).
   - Locates Vertex Palette (opcode `67`) and maps palette byte offsets to `MeshData` vertex indices.
   - Parses face/polygon opcodes and vertex-list records to build `MeshData::vertices` and `MeshData::indices`.
2. **3D Rendering**:
   - Delegates `MeshData` to `Model3DRender` for Direct3D 11 thumbnail rasterization and interactive orbit/pan/zoom preview windows.

## Entry Points

| Function | Purpose |
| --- | --- |
| `RenderFltStreamToBitmap` / `RenderFltToBitmap` | Parses `.flt` and renders a 3D thumbnail `HBITMAP`. |
| `RenderFltStreamToWindow` / `RenderFltToWindow` | Hosts an interactive 3D preview in `hwnd`. |
