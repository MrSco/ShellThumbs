#pragma once
#include <windows.h>
#include <objidl.h>

namespace ShellThumbs {

HRESULT RenderCurToBitmap(LPCWSTR filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderCurStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderCurToWindow(LPCWSTR filePath, HWND hwnd);
HRESULT RenderCurStreamToWindow(IStream* stream, HWND hwnd);

} // namespace ShellThumbs
