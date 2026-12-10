#pragma once
#include <windows.h>
#include <objidl.h>

namespace ShellThumbs {

HRESULT RenderTextureStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderTextureToBitmap(LPCWSTR filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderTextureStreamToWindow(IStream* stream, HWND hwnd);
HRESULT RenderTextureToWindow(LPCWSTR filePath, HWND hwnd);

} // namespace ShellThumbs
