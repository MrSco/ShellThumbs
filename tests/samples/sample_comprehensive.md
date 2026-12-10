# ShellThumbs Comprehensive Markdown Test (H1)

This document tests headings, GitHub-flavored HTML, media, tables, code blocks, lists, and interactive elements.

## Typography & Headings (H2)

### Heading Level 3 (H3)
#### Heading Level 4 (H4)
##### Heading Level 5 (H5)
###### Heading Level 6 (H6)

Paragraph with **bold**, *italic*, ***bold italic***, ~~strikethrough~~, `inline_code_pill`, <kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>P</kbd>, H<sub>2</sub>O, E=mc<sup>2</sup>, and emojis :rocket: :sparkles: :white_check_mark: :grinning:.

---

## GitHub Alerts & Blockquotes

> [!NOTE]
> Informational note block with **formatting** and [GitHub Link](https://github.com/jishnu-kv/ShellThumbs).

> [!TIP]
> Helpful tip for testing preview rendering.

> [!IMPORTANT]
> Important requirement callout.

> [!WARNING]
> Warning callout with `inline_code`.

> [!CAUTION]
> Caution callout block.

---

## Media & HTML Elements

<p align="center">
  <img src="../assets/logo_150x150.png" alt="ShellThumbs Logo" width="100" height="100"><br>
  <strong>Centered HTML Logo + Caption</strong>
</p>

### Animated GIF & Local Image
![Orbit Animation](orbit_animation.gif)

### Embedded Data-URI Image (Base64 PNG)
<img src="data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAoAAAAKCAYAAACNMs+9AAAAFUlEQVR42mNk+M9Qz0AEYBxVSF+FAP5FDvcfRYWgAAAAAElFTkSuQmCC" alt="Embedded Red Square" width="48" height="48">

### Video Reference (MP4)
<video src="Screen Recording 2026-11-25 100003.mp4" controls width="480">Your previewer does not play inline MP4 video.</video>

<details>
<summary>Expandable HTML &lt;details&gt; Section (Click to Toggle)</summary>

Inside collapsible details:
- Bullet item inside details
- `const int x = 42;`

</details>

---

## Lists & Task Lists

- Level 1 (filled circle)
  - Level 2 (outline circle)
    - Level 3 (square)
    - Another level 3 item
  - Another level 2 item
- Another level 1 item with a long wrapping sentence that should maintain proper left padding across wrapped lines
  - Nested item
    - Deeper item
- [x] Completed task item
- [ ] Pending task item

1. First numbered item
2. Second numbered item

---

## Wide Table (Horizontal Scrollbar & Longest-Width Columns)

| Format Extension | Category & Handler | Repository / Source Reference | Sample File Path | License & Notes |
| :--- | :---: | :--- | :--- | :--- |
| `sample.catpart` | CAD & Engineering (`ZipDocPrev`) | `SeeedDocument/SeeedStudio_3D_CAD_Models_Repository` | `V1.1_CAD_Assemblies/15x15_Precision_Bracket.CATPart` | None stated (public engineering reference) |
| `sample.catproduct` | CAD Assembly (`ZipDocPrev`) | `SeeedDocument/SeeedStudio_3D_CAD_Models_Repository` | `V1.2_CAD_Assemblies/Product_Main_Assembly.CATProduct` | None stated (assembly document) |
| `sample.afdesign` | Affinity Designer (`AffinityPrev`) | `NickBeeuwsaert/Affinity-Test-Vector-Designs` | `testDesigns/shape_test_complex_gradients.afdesign` | MIT License |
| `sample.sbsar` | Substance Archive (`ZipDocPrev`) | `Reinisch/Darkest-Dungeon-Substance-Materials` | `Assets/Substances/CreepPavement_01.sbsar` | See repository LICENSE |

---

## Code Blocks (Word Wrap & Neutral Background)

```cpp
// Long C++ line to verify horizontal word wrapping inside code blocks without overflowing the container border:
HRESULT RenderSamplePreview(const wchar_t* filePath, HWND parentHwnd, const std::wstring& extraOptions = L"--high-dpi --neutral-theme --wrap-enabled") {
    return S_OK;
}
```

```powershell
.\build.ps1 -Target github -Version 1.0.0.0 # Build GitHub / WinGet release with embedded ShellThumbs.dll
```
