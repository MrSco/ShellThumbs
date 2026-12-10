# Fonts (`.ttf`, `.otf`)

Header: [`src/formats/font/FontRender.h`](../../src/formats/font/FontRender.h)  
Implementation: [`src/formats/font/FontRender.cpp`](../../src/formats/font/FontRender.cpp)

Renders TrueType (`.ttf`) and OpenType (`.otf`) font files using a Windows Font Viewer waterfall (12–72 pt).

## Parsing & Rendering Logic

1. **OpenType `name` Table Parsing (`ParseOpenTypeNames`)**:
   - Reads the big-endian SFNT offset table and locates the `name` table to extract `familyName`, `styleName`, and `fullName`.
2. **Private Font Loading & Waterfall Rendering**:
   - Registers the font in-memory via `AddFontMemResourceEx` (so no system-wide font installation occurs).
   - **Thumbnails**: Renders a clean specimen card showing the font name and sample glyph/pangram preview into an `HBITMAP`.
   - **Preview Window**: Registers `ShellThumbsFontPreviewClass` and renders a scrollable Windows Font Viewer-style waterfall (12–72 pt) with theme-aware colors.

## Entry Points

| Function | Purpose |
| --- | --- |
| `RenderFontStreamToBitmap` / `RenderFontToBitmap` | Renders a font specimen thumbnail `HBITMAP`. |
| `RenderFontStreamToWindow` / `RenderFontToWindow` | Hosts a scrollable waterfall preview in `hwnd`. |
