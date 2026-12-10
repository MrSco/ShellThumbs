# STEP / IGES (`.step`, `.stp`, `.igs`, `.iges`)

Header: [`src/formats/step/StepRender.h`](../../src/formats/step/StepRender.h)  
Implementation: [`src/formats/step/StepRender.cpp`](../../src/formats/step/StepRender.cpp), [`earcut.hpp`](../../src/formats/step/earcut.hpp)

Parses ISO-10303-21 `.step`/`.stp` and `.igs`/`.iges` CAD B-Rep/curve entities and renders them as 3D meshes via Direct3D 11.

## Parsing & Rendering Logic

1. **Entity & Face Triangulation**:
   - Parses `CARTESIAN_POINT`, `VERTEX_POINT`, `EDGE_CURVE`, `ORIENTED_EDGE`, `FACE_BOUND`, and `ADVANCED_FACE` entities.
   - Triangulates planar/polygonal face loops using `earcut.hpp` into `MeshData`.
2. **3D Rendering**:
   - Delegates `MeshData` to `Model3DRender` for Direct3D 11 thumbnail rasterization and interactive orbit/pan/zoom preview windows.

## Entry Points

| Function | Purpose |
| --- | --- |
| `RenderStepStreamToBitmap` / `RenderStepToBitmap` | Parses STEP/IGES and renders a 3D thumbnail `HBITMAP`. |
| `RenderStepStreamToWindow` / `RenderStepToWindow` | Hosts an interactive 3D preview in `hwnd`. |
