#pragma once
#include <windows.h>
#include <objidl.h>

namespace ShellThumbs {

// HDR (Radiance RGBE)
HRESULT RenderHdrToBitmap(LPCWSTR filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderHdrStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderHdrToWindow(LPCWSTR filePath, HWND hwnd);
HRESULT RenderHdrStreamToWindow(IStream* stream, HWND hwnd);

// EXR (OpenEXR)
HRESULT RenderExrToBitmap(LPCWSTR filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderExrStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderExrToWindow(LPCWSTR filePath, HWND hwnd);
HRESULT RenderExrStreamToWindow(IStream* stream, HWND hwnd);

} // namespace ShellThumbs
