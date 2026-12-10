#pragma once
#include <windows.h>
#include <objidl.h>

namespace ShellThumbs {

HRESULT RenderCbzStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderCbzToBitmap(LPCWSTR filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderCbzStreamToWindow(IStream* stream, HWND hwnd);
HRESULT RenderCbzToWindow(LPCWSTR filePath, HWND hwnd);

} // namespace ShellThumbs
