#pragma once
#include <windows.h>
#include <objidl.h>

HRESULT RenderFcstdToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderFcstdStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderFcstdToWindow(const wchar_t* filePath, HWND hwnd);
HRESULT RenderFcstdStreamToWindow(IStream* stream, HWND hwnd);
