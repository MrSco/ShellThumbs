#pragma once
#include <windows.h>
#include <objidl.h>

namespace ShellThumbs {

HRESULT RenderProcreateStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderProcreateToBitmap(LPCWSTR filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderProcreateStreamToWindow(IStream* stream, HWND hwnd);
HRESULT RenderProcreateToWindow(LPCWSTR filePath, HWND hwnd);

} // namespace ShellThumbs
