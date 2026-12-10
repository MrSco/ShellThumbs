# InDesign (`.indd`, `.idml`)

Header: [`src/formats/indd/InddRender.h`](../../src/formats/indd/InddRender.h)  
Implementation: [`src/formats/indd/InddRender.cpp`](../../src/formats/indd/InddRender.cpp)

Extracts and renders embedded XMP JPEG previews from Adobe InDesign `.indd` and `.idml` files.

## Parsing & Rendering Logic

1. **XMP Packet Extraction**:
   - **`.idml`**: Opens the ZIP archive and reads `META-INF/metadata.xml`.
   - **`.indd`**: Scans the binary document for embedded `<?xpacket begin ... ?> ... <?xpacket end?>` XMP packets.
2. **Base64 JPEG Decoding**:
   - Locates `xmpGImg:image`, strips XML `&#xA;` newline entities, and decodes the Base64 payload into raw JPEG bytes.
3. **WIC Decoding**:
   - Hands the JPEG bytes to WIC for scaling and `32bpp` `HBITMAP` output or `hwnd` preview rendering.

## Entry Points

| Function | Purpose |
| --- | --- |
| `RenderInddStreamToBitmap` / `RenderInddToBitmap` | Extracts and decodes the `.indd`/`.idml` preview to `HBITMAP`. |
| `RenderInddStreamToWindow` / `RenderInddToWindow` | Displays the `.indd`/`.idml` preview in `hwnd`. |
