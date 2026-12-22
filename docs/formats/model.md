# Model (`.stl`, `.3mf`, `.glb`, `.gltf`, `.fbx`, `.obj`, `.ply`; also draws `.step`, `.stp`)

Source: [`src/formats/model`](../../src/formats/model). Told apart by their contents, not their extension.

| File | What it does |
| --- | --- |
| `formats.cpp`, `loaders.cpp` | Recognise and read STL, OBJ, PLY, GLB and glTF (glTF with [cgltf](../../third_party/cgltf)) |
| `threemf.cpp`, `zip.cpp` | 3MF: parts, colours, Bambu/Orca plates, beam lattices, and the slicer's own picture when there is no shape |
| `fbx.cpp` | FBX with [ufbx](../../third_party/ufbx) |
| `textures.cpp` | PNG and JPEG pictures inside a model, decoded by Windows |
| `render.cpp` | Draws on the CPU: every thumbnail, and the pane until Direct3D is ready |
| `gpu.cpp`, `shaders.hlsl` | Draws the pane with Direct3D 11. Must look the same as `render.cpp` |
| `ModelRender.cpp` | The thumbnail and preview entry points, and the pane: turn, pan, zoom, size, triangle count |

After changing `shaders.hlsl`, run `src/formats/model/`'s shaders through `fxc` again to make the `.h` files.

`.gltf` may keep its data in a separate `.bin`, `.png` or `.jpg`. Only plain names in the same folder are read: no folders, drives, links or addresses (`PlainName` in `mesh.h`). Windows makes thumbnails from the file alone, so such a file has a preview but may keep its icon; a `.gltf` with everything inside gets a thumbnail too.
