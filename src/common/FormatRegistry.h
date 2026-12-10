// SPDX-License-Identifier: MIT
// FormatRegistry.h: Central registry mapping file extensions and COM CLSIDs to thumbnail
// and preview renderers (shared between ShellThumbs.dll and ShellThumbs.exe).
#pragma once
#include <windows.h>
#include <objidl.h>
#include <vector>
#include <string>

namespace ShellThumbs {

typedef HRESULT (*ThumbnailRenderFunc)(LPCWSTR filePath, IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
typedef HRESULT (*PreviewRenderFunc)(LPCWSTR filePath, IStream* stream, HWND hwnd);

enum class FormatCategory {
    Svg,
    Vector,
    Mesh3D,
    Cad,
    Cnc,
    Media,
    Raw,
    Document,
    Table,
    Font,
};

struct FormatDescriptor {
    const wchar_t* extension;   // e.g. L".dxf"
    const wchar_t* displayName; // e.g. L"AutoCAD Drawing"
    const wchar_t* badgeText;   // e.g. L".DXF"
    const wchar_t* handlerName; // e.g. L"AutoCAD DXF Preview Handler"
    GUID clsidThumbnail;
    GUID clsidPreview;
    ThumbnailRenderFunc renderThumbnail;
    PreviewRenderFunc renderPreview;
    bool preferFilePath; // If true, preview handler requests IInitializeWithFile
    FormatCategory category = FormatCategory::Document;
};

/// Central registry of all supported format descriptors.
class FormatRegistry {
  public:
    /// Returns the complete table of registered formats.
    static const std::vector<FormatDescriptor>& GetAllFormats();
    /// Looks up a format by its thumbnail or preview CLSID; sets `isThumbnail` accordingly.
    static const FormatDescriptor* FindByClsid(REFCLSID clsid, bool& isThumbnail);
    /// Looks up a format by case-insensitive file extension (e.g. L".svg").
    static const FormatDescriptor* FindByExtension(const wchar_t* ext);
};

} // namespace ShellThumbs
