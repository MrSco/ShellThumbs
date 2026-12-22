# Security

A preview runs as soon as someone selects a file, and a thumbnail as soon as they open its folder, so every file is treated as hostile. The rules:

1. Nothing a file names is opened: no network paths, no drives, no web addresses. There are two exceptions: a `.gltf`'s data, by plain name in the file's own folder, and the pictures in a Markdown file, by a path relative to the file.
2. Windows' own protections stay on: the low-integrity preview host, the separate thumbnail host, and the block on previewing files marked as downloaded.
3. Every size, count and offset in a file is checked before use, and time and memory are limited.
4. Each fix comes with a broken file in `tests/hostile_models.cpp` or `tests/broken/`.

## Reporting a vulnerability

Please don't open a public issue. Use *Report a vulnerability* on this repository's Security tab, or, for the original, contact its maintainer through [jishnu-kv/ShellThumbs](https://github.com/jishnu-kv/ShellThumbs/security).

## Changed from the original 1.0

| Where | Problem | Fix |
| --- | --- | --- |
| Preview host | File managers other than File Explorer start the preview host with the user's full rights | It drops its own process to low integrity before reading a file. It has a host to itself, so other previewers aren't affected |
| Markdown | A picture's address could be any path, including `\\server\share`, which can send the user's Windows sign-in hash to that server | Relative paths only |
| STL, GLB, glTF, FBX, OBJ, PLY | Counts and offsets were trusted | Replaced by the readers in `src/formats/model` |
| STEP | Endless loop and memory growth on a damaged statement; reading past a curve's points; repeat counts taken from the file | Fixed, with limits on triangles, parts, depth and time |
| IGES | Curves that contain themselves; huge counts; endless search in unordered knots | Limited in depth and number |
| USD, DAE | Text read past its end; vertex offsets trusted | Copied with an end mark; offsets checked |
| XCF | Sizes that wrap around, writing outside a layer; endless property loop | Checked without overflow |
| G-code, bgcode | Text read past its end; block sizes trusted | Same |
| ZIP based (KRA, CDR, IDML, SKP, FCStd and others) | Offsets that wrap around; stored sizes trusted | Checked without overflow |
| OLE based (MAX, PPT, Solid Edge, SolidWorks) | Chains that loop; name lengths trusted | Loops found; lengths limited |
| Camera RAW, DWG, resin slices | Offsets that wrap around | Checked without overflow |
| QOI, TGA, DDS, PCX, GIF, APNG | A small file could claim a picture of many gigabytes | Claimed size checked first; animations limited to 512 MB |
| TTF, OTF | Name table read past its end | Checked |

## How it is tested

- `tests/run_tests.bat` runs every broken file through the built DLL, each in its own process, and fails on a crash the handlers would have hidden, more than 10 seconds, or more than 2 GB.
- `tests/fuzz_models.cpp` is a libFuzzer target for the 3D readers.
- For this fork, randomly damaged copies of every sample were also run through an AddressSanitizer build of the DLL, thumbnails and previews both.

## Known limits

- Formats without a sample file in `tests/samples` (about 100 of the 172) were only read through, not fuzzed.
- Thumbnails are made in Windows' separate thumbnail host, which runs with the user's normal rights.
- Low integrity stops a process changing the user's files, not reading them.
- If a file manager loads the previewer into itself instead of using the preview host, there is no sandbox.
