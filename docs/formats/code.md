# Code & Script Files

Header: [`src/formats/code/CodeRender.h`](../../src/formats/code/CodeRender.h)  
Implementation: [`src/formats/code/CodeRender.cpp`](../../src/formats/code/CodeRender.cpp)

Renders 636 developer code and script extensions (grouped into 3 `CodeGroup` buckets in `CodeExtensions.h`) with syntax highlighting for both Explorer thumbnails and scrollable preview windows.

## Parsing & Rendering Logic

1. **Language Classification (`CodeLang`)**:
   - Maps file extensions and filenames (e.g. `CMakeLists.txt`, `Dockerfile`) to 33+ `CodeLang` categories (C/C++, C#, Java, Python, JS/TS, Rust, Go, HTML/XML, CSS, JSON, YAML, TOML/INI, SQL, Markdown, PowerShell, Batch, Shell, etc.).
2. **Syntax Tokenization & GDI Rendering**:
   - Tokenizes keywords, strings, comments, numbers, and preprocessor directives per language.
   - Reads user preferences from `HKCU\Software\ShellThumbs\Settings` (`CodeWordWrap`, `CodeLineNumbers`, `CodeFontFamily`).
   - **Thumbnails**: Renders a compact, syntax-highlighted code card into a `32bpp` `HBITMAP`.
   - **Preview Window**: Hosts a scrollable Win32 preview window with line-number gutter, optional word wrap, and theme-aware dark/light colors.

## Entry Points

| Function | Purpose |
| --- | --- |
| `RenderCodeStreamToBitmap` / `RenderCodeToBitmap` | Renders a syntax-highlighted thumbnail `HBITMAP`. |
| `RenderCodeStreamToWindow` / `RenderCodeToWindow` | Hosts a scrollable syntax-highlighted preview in `hwnd`. |
