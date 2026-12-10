#pragma once
#include <windows.h>
#include <objidl.h>

HRESULT RenderAmfStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderAmfToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderAmfStreamToWindow(IStream* stream, HWND hwnd);
HRESULT RenderAmfToWindow(const wchar_t* filePath, HWND hwnd);
