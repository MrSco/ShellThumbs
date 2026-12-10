# EPUB (Electronic Publication)

Header: [`src/formats/epub/EpubRender.h`](../../src/formats/epub/EpubRender.h)  
Implementation: [`src/formats/epub/EpubRender.cpp`](../../src/formats/epub/EpubRender.cpp)

Extracts and renders cover artwork from `.epub` e-book archives.

## Parsing & Rendering Logic

1. **ZIP Central Directory Scan (`ExtractEpubCoverImage`)**:
   - Reads the `.epub` ZIP central directory via `ReadZipCentralDirectory`.
   - Filters for `.jpg`, `.jpeg`, `.png`, `.webp`, and `.bmp` entries.
   - Scores candidates by filename: `cover` (+100), `front`/`title` (+60), `thumb`/`preview` (+40), or other image (+10), breaking ties by largest uncompressed size.
   - Extracts the top-scoring image via `ExtractZipFileData`.
2. **WIC Decoding**:
   - Decodes the cover image via `ShellThumbs::DecodeWicImage` into an `HBITMAP` or paints it into `hwnd`.

## Entry Points

| Function | Purpose |
| --- | --- |
| `RenderEpubStreamToBitmap` / `RenderEpubToBitmap` | Extracts and decodes the `.epub` cover to `HBITMAP`. |
| `RenderEpubStreamToWindow` / `RenderEpubToWindow` | Displays the `.epub` cover in `hwnd`. |
