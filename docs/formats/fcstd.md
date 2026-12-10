# FCStd (FreeCAD Document)

Header: [`src/formats/fcstd/FcstdRender.h`](../../src/formats/fcstd/FcstdRender.h)  
Implementation: [`src/formats/fcstd/FcstdRender.cpp`](../../src/formats/fcstd/FcstdRender.cpp)

Extracts and renders embedded preview thumbnails from FreeCAD `.fcstd` ZIP archives.

## Parsing & Rendering Logic

1. **ZIP Archive Search (`ExtractFcstdImage`)**:
   - Reads the `.fcstd` ZIP central directory via `ReadZipCentralDirectory`.
   - Searches entries in priority order: `thumbnail.png`, then any `.png`/`.jpg`/`.jpeg` containing `thumbnail` or `preview`, then any `.png`/`.jpg`/`.jpeg`.
   - Extracts the selected entry via `ExtractZipFileData`.
2. **WIC Decoding**:
   - Decodes the extracted image via `ShellThumbs::DecodeWicImage` into an `HBITMAP` or paints it into `hwnd`.

## Entry Points

| Function | Purpose |
| --- | --- |
| `RenderFcstdStreamToBitmap` / `RenderFcstdToBitmap` | Extracts and decodes the `.fcstd` thumbnail to `HBITMAP`. |
| `RenderFcstdStreamToWindow` / `RenderFcstdToWindow` | Displays the `.fcstd` preview in `hwnd`. |
