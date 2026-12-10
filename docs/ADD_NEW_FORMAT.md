# Add a New Format to ShellThumbs (AI Agent Prompt)

Copy and paste this prompt to an AI coding agent when adding support for a new file format:

```markdown
I want to add thumbnail and preview support for the `.<ext>` format to ShellThumbs.

Sample file path: `I:\ShellThumbs\Samples\<sample_file>.<ext>`

Please follow these steps:
1. **Inspect the sample file**:
   - Check the file header, container type (ZIP, OLE2, TIFF, text, binary, etc.), and whether it has an embedded thumbnail (PNG, JPEG, BMP, etc.).
   - If it does NOT have an embedded thumbnail, check whether a thumbnail and interactive/static preview can be generated from the file's geometry, vector, or text data.
2. **Create an implementation plan**:
   - Before writing code, outline which files will be modified/added:
     - `src/common/Guids.h` (unique thumbnail & preview CLSIDs)
     - `src/formats/<format>/` (decoder/renderer using Direct2D, DirectWrite, Direct3D 11, or WIC)
     - `src/common/FormatRegistry.cpp` & `.h` (register `FormatDescriptor` with `ST_HANDLERS(...)` and `FormatCategory` in the single `s_formats` table)
     - `src/app/state/FormatMeta.cpp` (add display metadata for the new extension)
     - `ShellThumbs.vcxproj` (add new `.cpp`/`.h` files)
3. **Implement and verify**:
   - Build `ShellThumbs.dll` using `.\build.ps1 -Target portable -SkipApp -Fast`.
   - Run `tests\run_tests.bat <ext>` and verify that `test_app.exe`, `tests/output/thumbnails/<ext>_thumb.png`, and `tests/output/previews/<ext>_preview.png` pass with non-blank content.
   - Update `docs/FORMATS.md` and `README.md`, then run `python scripts/check_format_sync.py --strict-docs`.
```
