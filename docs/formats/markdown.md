# Markdown (`.md` + 8 aliases)

Header: [`src/formats/markdown/MarkdownRender.h`](../../src/formats/markdown/MarkdownRender.h)  
Implementation: [`src/formats/markdown/MarkdownRender.cpp`](../../src/formats/markdown/MarkdownRender.cpp), [`MarkdownLayout.hpp`](../../src/formats/markdown/MarkdownLayout.hpp)

Renders GitHub-Flavored Markdown documents using Direct2D and DirectWrite with $O(1)$ viewport culling.

## Parsing & Rendering Logic

1. **Two-Pass Architecture**:
   - **Layout Pass (`ComputeDocumentLayout`)**: Parses headings, paragraphs, code blocks, blockquotes, lists, tables, horizontal rules, `<details>`/`<summary>` blocks, and inline formatting (bold, italic, code, links) into `BlockNode`s.
   - **Viewport Rendering (`RenderDocumentViewport`)**: Culls blocks outside `[viewTop, viewBottom]`, centers viewports wider than `880px` (`min 36px` margin), uses `D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT` for emoji, and bridges inline link underlines on the text baseline.
2. **Interactive Preview**:
   - Tracks hit targets (`linkTargets`, `toggleTargets`, `copyTargets`, `tableScrollTargets`, `videoTargets`) for clicking links, toggling `<details>`, and copying code blocks.

## Entry Points

| Function | Purpose |
| --- | --- |
| `RenderMarkdownStreamToBitmap` / `RenderMarkdownToBitmap` | Renders the top of a Markdown document into an `HBITMAP`. |
| `RenderMarkdownStreamToWindow` / `RenderMarkdownToWindow` | Hosts the scrollable Direct2D Markdown preview in `hwnd`. |
