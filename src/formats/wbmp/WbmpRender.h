#pragma once
#include <windows.h>
#include <objidl.h>

HRESULT RenderWbmpToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderWbmpStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderWbmpToWindow(const wchar_t* filePath, HWND hwnd);
HRESULT RenderWbmpStreamToWindow(IStream* stream, HWND hwnd);
