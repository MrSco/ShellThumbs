# Troubleshooting ShellThumbs & Explorer Thumbnails

## 1. Blank or Stale Thumbnails in File Explorer
Windows Explorer caches thumbnails persistently in `%LOCALAPPDATA%\Microsoft\Windows\Explorer\thumbcache_*.db`.

- **In-App**: Click **Restart Explorer** in the top banner of `ShellThumbs.exe` to flush Explorer's cache and reload `prevhost.exe`.
- **Command Line**:
  ```cmd
  ie4uinit.exe -show
  taskkill /f /im explorer.exe & start explorer.exe
  ```

## 2. Broken Thumbnails for Other Apps / Standard Images (`.jpg`, `.png`, `.pdf`, `.mp4`)
If thumbnails for unrelated formats broke (for example, after an older build or another shell extension wrote into shared Windows `AppX...` `UserChoice` ProgIDs), run the cleanup script from the repository root:

```powershell
powershell -ExecutionPolicy Bypass -File .\scripts\Reset-ThumbnailRegistry.ps1
```

This script:
1. Stops `explorer.exe` to release locks on thumbnail caches.
2. Removes rogue `ShellEx` overrides under `HKCU\Software\Classes\<ProgId>` (such as `AppX*` and `Chrome*`).
3. Purges stale ShellThumbs CLSIDs and `PreviewHandlers` entries from `HKCU`.
4. Deletes corrupted `thumbcache_*.db` and `iconcache_*.db` files and restarts `explorer.exe`.

## 3. Conflicting Third-Party Shell Extensions
If thumbnails or previews do not appear for 3D, CAD, or SVG files, another installed handler (such as PowerToys SVG/Markdown preview, Windows 3D Viewer, SageThumbs, or QuickLook) may have higher priority. Disable the conflicting format handler in that tool and click **Restart Explorer** in ShellThumbs.
