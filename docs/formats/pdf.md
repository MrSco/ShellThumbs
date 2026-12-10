# PDF (Portable Document Format)

Header: [`src/formats/pdf/PdfRender.h`](../../src/formats/pdf/PdfRender.h)  
Implementation: [`src/formats/pdf/PdfRender.cpp`](../../src/formats/pdf/PdfRender.cpp)

Renders `.pdf` documents using Windows' native `Windows.Data.Pdf` WinRT API and Direct2D/Direct3D 11.

## Parsing & Rendering Logic

1. **WinRT PDF Rasterization**:
   - Loads the PDF via `Windows::Data::Pdf::PdfDocument::LoadFromStreamAsync` / `LoadFromFileAsync`.
   - Renders page 0 into an `HBITMAP` for Explorer thumbnails.
2. **Multi-Page Preview Window**:
   - Registers `ShellThumbsPdfPreviewWindowClass` and renders pages using Direct2D/Direct3D 11 (`d2d1_1.h`, `d3d11.h`) with scroll support and theme-aware background.

## Entry Points

| Function | Purpose |
| --- | --- |
| `RenderPdfToBitmap` / `RenderPdfStreamToBitmap` | Renders page 0 of a PDF into an `HBITMAP`. |
| `RenderPdfToWindow` / `RenderPdfStreamToWindow` | Hosts a scrollable multi-page PDF preview in `hwnd`. |
