# Procreate (`.procreate`)

Header: [`src/formats/procreate/ProcreateRender.h`](../../src/formats/procreate/ProcreateRender.h)  
Implementation: [`src/formats/procreate/ProcreateRender.cpp`](../../src/formats/procreate/ProcreateRender.cpp)

Extracts and renders embedded QuickLook thumbnails from Procreate `.procreate` ZIP archives.

## Parsing & Rendering Logic

1. **ZIP Archive Search (`ExtractProcreateThumbnail`)**:
   - Reads the `.procreate` ZIP central directory via `ReadZipCentralDirectory`.
   - Searches for `QuickLook/Thumbnail.png` (or any `Thumbnail.png`), falling back to any non-`__MACOSX` `.png` in the archive.
2. **WIC Decoding**:
   - Decodes the extracted PNG via `ShellThumbs::DecodeWicImage` into an `HBITMAP` or paints it into `hwnd`.

## Entry Points

| Function | Purpose |
| --- | --- |
| `RenderProcreateStreamToBitmap` / `RenderProcreateToBitmap` | Extracts and decodes the `.procreate` thumbnail to `HBITMAP`. |
| `RenderProcreateStreamToWindow` / `RenderProcreateToWindow` | Displays the `.procreate` preview in `hwnd`. |
