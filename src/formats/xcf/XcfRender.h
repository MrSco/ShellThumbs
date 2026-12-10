#pragma once
#include <windows.h>
#include <objidl.h>

HRESULT RenderXcfToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderXcfStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderXcfToWindow(const wchar_t* filePath, HWND hwnd);
HRESULT RenderXcfStreamToWindow(IStream* stream, HWND hwnd);
