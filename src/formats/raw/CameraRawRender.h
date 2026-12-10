#pragma once
#include <windows.h>
#include <objidl.h>

namespace ShellThumbs {

HRESULT RenderCameraRawStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderCameraRawToBitmap(LPCWSTR filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderCameraRawStreamToWindow(IStream* stream, HWND hwnd);
HRESULT RenderCameraRawToWindow(LPCWSTR filePath, HWND hwnd);

} // namespace ShellThumbs
