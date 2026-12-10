#pragma once
#include <windows.h>
#include <objidl.h>

HRESULT RenderDwgToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderDwgStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderDwgToWindow(const wchar_t* filePath, HWND hwnd);
HRESULT RenderDwgStreamToWindow(IStream* stream, HWND hwnd);
