# CSV / TSV (Tabular Data)

Header: [`src/formats/csv/CsvRender.h`](../../src/formats/csv/CsvRender.h)  
Implementation: [`src/formats/csv/CsvRender.cpp`](../../src/formats/csv/CsvRender.cpp)

Renders `.csv` (comma-separated) and `.tsv` (tab-separated) files as formatted data tables.

## Parsing & Rendering Logic

1. **Table Parsing (`TableData`)**:
   - Parses rows and columns respecting quoted fields and escaped quotes, without emitting synthetic trailing blank rows.
   - Detects numeric columns (`isNumericCol`) for right-alignment and computes column widths (`colWidths`) from cell content.
2. **Theme & Settings**:
   - Reads `TableTheme` and `TableMaxRows` from `HKCU\Software\ShellThumbs\Settings`.
   - Applies `TableTheme` colors for header, alternating even/odd rows, cell grid lines, row-number gutter, and info bar.
3. **Rendering**:
   - **Thumbnails**: Draws a crisp tabular preview card into an `HBITMAP`.
   - **Preview Window**: Registers `ShellThumbsTablePreviewClass` and renders a scrollable table view with sticky header, row gutter, and file metadata bar.

## Entry Points

| Function | Purpose |
| --- | --- |
| `RenderCsvStreamToBitmap` / `RenderCsvToBitmap` | Renders a tabular thumbnail `HBITMAP`. |
| `RenderCsvStreamToWindow` / `RenderCsvToWindow` | Hosts a scrollable table preview in `hwnd`. |
