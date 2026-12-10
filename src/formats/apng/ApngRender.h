#pragma once
#include <windows.h>
#include <objidl.h>

HRESULT RenderApngToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderApngStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderApngToWindow(const wchar_t* filePath, IStream* stream, HWND hwnd);
