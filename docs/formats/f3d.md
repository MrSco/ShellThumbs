# F3D (Autodesk Fusion 360 Archive)

Header: [`src/formats/f3d/F3dRender.h`](../../src/formats/f3d/F3dRender.h)  
Implementation: [`src/formats/f3d/F3dRender.cpp`](../../src/formats/f3d/F3dRender.cpp)

Extracts and renders embedded preview thumbnails from Autodesk Fusion 360 `.f3d` archives.

## Parsing & Rendering Logic

1. **ZIP Archive Search (`ExtractF3dImage`)**:
   - Reads the `.f3d` ZIP central directory via `ReadZipCentralDirectory`.
   - Searches entries in priority order:
     1. Exact/suffix match for `small.png`
     2. Filename containing `preview` (`.png`, `.jpg`, `.jpeg`)
     3. Filename containing `thumb` (`.png`, `.jpg`, `.jpeg`)
     4. Any `.png`, `.jpg`, or `.jpeg` image
   - Extracts the selected entry via `ExtractZipFileData`.
2. **WIC Decoding**:
   - Decodes the extracted image via `ShellThumbs::DecodeWicImage` into an `HBITMAP` or paints it into `hwnd`.

## Entry Points

| Function | Purpose |
| --- | --- |
| `RenderF3dStreamToBitmap` / `RenderF3dToBitmap` | Extracts and decodes the `.f3d` preview to `HBITMAP`. |
| `RenderF3dStreamToWindow` / `RenderF3dToWindow` | Displays the `.f3d` preview in `hwnd`. |
