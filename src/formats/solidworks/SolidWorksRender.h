#pragma once
#include <windows.h>
#include <objidl.h>

namespace ShellThumbs {

HRESULT RenderSolidWorksStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderSolidWorksToBitmap(LPCWSTR filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderSolidWorksStreamToWindow(IStream* stream, HWND hwnd);
HRESULT RenderSolidWorksToWindow(LPCWSTR filePath, HWND hwnd);

} // namespace ShellThumbs
