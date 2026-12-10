# DWF (Autodesk Design Web Format)

Header: [`src/formats/dwf/DwfRender.h`](../../src/formats/dwf/DwfRender.h)  
Implementation: [`src/formats/dwf/DwfRender.cpp`](../../src/formats/dwf/DwfRender.cpp)

Extracts and renders embedded preview thumbnails from `.dwf` CAD publishing files.

## Parsing & Rendering Logic

1. **ZIP Package Inspection (`ExtractDwfThumbnail`)**:
   - Reads the ZIP central directory via `ReadZipCentralDirectory`.
   - Scores `.bmp`, `.png`, and `.jpg`/`.jpeg` entries, prioritizing names containing `thumbnail` (+100), `preview` (+90), `icon` (+50), and `section`/`emodel` (+40).
   - Extracts the highest-scoring entry via `ExtractZipFileData`.
2. **Raw BMP Fallback**:
   - If the file is not a ZIP package, scans raw bytes for an embedded `BM` (`BITMAPFILEHEADER`) signature.
3. **WIC Decoding**:
   - Decodes the extracted image via WIC into an `HBITMAP` or paints it into `hwnd`.

## Entry Points

| Function | Purpose |
| --- | --- |
| `RenderDwfToBitmap` / `RenderDwfStreamToBitmap` | Extracts and decodes the `.dwf` thumbnail to `HBITMAP`. |
| `RenderDwfToWindow` / `RenderDwfStreamToWindow` | Displays the `.dwf` preview in `hwnd`. |
