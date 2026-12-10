# CBZ (Comic Book ZIP Archive)

Header: [`src/formats/cbz/CbzRender.h`](../../src/formats/cbz/CbzRender.h)  
Implementation: [`src/formats/cbz/CbzRender.cpp`](../../src/formats/cbz/CbzRender.cpp)

Renders `.cbz` comic book archives by extracting and decoding the cover / first page image.

## Parsing & Rendering Logic

1. **ZIP Central Directory Scan (`ExtractCbzCover`)**:
   - Reads the ZIP central directory using `ReadZipCentralDirectory` (`src/common/ZipExtractor.h`).
   - Filters entries with `IsImageEntry`, accepting `.jpg`, `.jpeg`, `.png`, `.webp`, `.bmp`, and `.gif` while ignoring OS metadata (`__MACOSX`, `Thumbs.db`, and directory entries).
   - Sorts matching image entries lexicographically so the cover / first page (e.g. `000.jpg`, `001.jpg`, `cover.jpg`) is selected first.
   - Extracts the selected entry's bytes via `ExtractZipFileData`.
2. **WIC Decoding & Rendering**:
   - Decodes the extracted cover image via `ShellThumbs::DecodeWicImage` to an `HBITMAP` for thumbnails, or aspect-fits it into `hwnd` for preview windows.

## Entry Points

| Function | Purpose |
| --- | --- |
| `RenderCbzStreamToBitmap` | Extracts the cover from `stream` and decodes it to an `HBITMAP`. |
| `RenderCbzToBitmap` | Extracts the cover from `filePath` and decodes it to an `HBITMAP`. |
| `RenderCbzStreamToWindow` | Renders the cover from `stream` into `hwnd`. |
| `RenderCbzToWindow` | Renders the cover from `filePath` into `hwnd`. |
