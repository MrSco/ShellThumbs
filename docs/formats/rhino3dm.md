# Rhino 3D (`.3dm`)

Header: [`src/formats/rhino3dm/Rhino3dmRender.h`](../../src/formats/rhino3dm/Rhino3dmRender.h)  
Implementation: [`src/formats/rhino3dm/Rhino3dmRender.cpp`](../../src/formats/rhino3dm/Rhino3dmRender.cpp)

Extracts and renders embedded preview images from McNeel Rhinoceros `.3dm` files.

## Parsing & Rendering Logic

1. **Embedded Preview Extraction (`Extract3dmPreview`)**:
   - Parses the `.3dm` openNURBS header/property chunks to locate the embedded DIB/BMP or PNG preview image.
2. **WIC Decoding & Theme-Aware Preview**:
   - Decodes the extracted preview into a `32bpp` `HBITMAP` for thumbnails, or paints it into `hwnd` with `IsHostDarkMode()` background matching.

## Entry Points

| Function | Purpose |
| --- | --- |
| `RenderRhino3dmToBitmap` / `RenderRhino3dmStreamToBitmap` | Extracts and decodes the `.3dm` preview to `HBITMAP`. |
| `RenderRhino3dmToWindow` / `RenderRhino3dmStreamToWindow` | Displays the `.3dm` preview in `hwnd`. |
