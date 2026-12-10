# AMF (Additive Manufacturing File)

Header: [`src/formats/amf/AmfRender.h`](../../src/formats/amf/AmfRender.h)  
Implementation: [`src/formats/amf/AmfRender.cpp`](../../src/formats/amf/AmfRender.cpp)

Renders `.amf` 3D printing / additive manufacturing mesh files into thumbnails and interactive Direct3D 11 preview windows.

## Parsing & Rendering Logic

1. **Container Detection**: `.amf` files may be plain-text XML or a ZIP-compressed XML archive. `AmfRender.cpp` checks for a ZIP archive and extracts the XML payload via `ZipExtractor` if needed.
2. **XML Mesh Extraction (`ParseAmf`)**:
   - Scans for `<object>` blocks and tracks `baseVertexIdx` so multiple objects merge cleanly into a single `MeshData`.
   - Inside `<vertices>`, parses each `<coordinates>` block (`<x>`, `<y>`, `<z>`), updates the axis-aligned bounding box (`bMin`/`bMax`), and appends vertices.
   - Inside `<volume>`, parses each `<triangle>` block (`<v1>`, `<v2>`, `<v3>`), offsets indices by `baseVertexIdx`, and validates bounds before appending to `MeshData::indices`.
3. **3D Rendering**: Delegates the populated `MeshData` to `Model3DRender` (`src/formats/model3d/Model3DRender.h`) for Direct3D 11 offscreen thumbnail rasterization or interactive orbit/pan/zoom preview rendering.

## Entry Points

| Function | Purpose |
| --- | --- |
| `RenderAmfStreamToBitmap` | Parses an `IStream*` and renders a 3D thumbnail `HBITMAP` at `(width, height)`. |
| `RenderAmfToBitmap` | Reads a file from disk and renders a 3D thumbnail `HBITMAP`. |
| `RenderAmfStreamToWindow` | Parses an `IStream*` and hosts an interactive 3D preview in `hwnd`. |
| `RenderAmfToWindow` | Reads a file from disk and hosts an interactive 3D preview in `hwnd`. |
