# ZipDoc (Office, OpenDocument & Design Archives)

Header: [`src/formats/zipdoc/ZipDocRender.h`](../../src/formats/zipdoc/ZipDocRender.h)  
Implementation: [`src/formats/zipdoc/ZipDocRender.cpp`](../../src/formats/zipdoc/ZipDocRender.cpp)

Consolidated extractor for ZIP-based document and design formats that embed preview thumbnails:
- **Microsoft Office**: `.docx`, `.xlsx`, `.pptx`, `.dotx`, `.xltx`, `.potx`, `.vsdx` (`docProps/thumbnail.*`)
- **OpenDocument**: `.odt`, `.ods`, `.odp`, `.odg`, `.ott`, `.ots`, `.otp`, `.otg` (`Thumbnails/thumbnail.png`)
- **XPS / OpenXPS**: `.xps`, `.oxps`
- **Design & Productivity**: `.ora` (OpenRaster `Thumbnails/thumbnail.png`), `.xmind`, `.sketch`, `.fig`, `.xd`, `.pages`, `.numbers`, `.key`, `.lxf`, `.tilt`

## Parsing & Rendering Logic

1. **ZIP Central Directory Scan**:
   - Reads the ZIP central directory via `ReadZipCentralDirectory` and locates the format's embedded thumbnail entry (`thumbnail.png`, `thumbnail.jpeg`, `preview.png`, etc.).
2. **WIC Decoding**:
   - Extracts the thumbnail bytes via `ExtractZipFileData` and decodes via WIC into a `32bpp` `HBITMAP` or paints aspect-fitted into `hwnd`.

## Entry Points

| Function | Purpose |
| --- | --- |
| `RenderZipDocStreamToBitmap` / `RenderZipDocToBitmap` | Extracts and decodes the embedded thumbnail to `HBITMAP`. |
| `RenderZipDocStreamToWindow` / `RenderZipDocToWindow` | Displays the embedded preview in `hwnd`. |
