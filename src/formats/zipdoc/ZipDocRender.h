#pragma once
#include <windows.h>
#include <objidl.h>

namespace ShellThumbs {

// Render ZIP-based format to HBITMAP (Thumbnail)
HRESULT RenderZipDocStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderZipDocToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap);

// Render ZIP-based format to Window (Preview)
HRESULT RenderZipDocStreamToWindow(IStream* stream, HWND hwnd);
HRESULT RenderZipDocToWindow(const wchar_t* filePath, HWND hwnd);

} // namespace ShellThumbs
