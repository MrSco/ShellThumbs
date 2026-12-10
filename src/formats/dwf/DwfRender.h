#pragma once
#include <windows.h>
#include <objidl.h>

HRESULT RenderDwfStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderDwfToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderDwfStreamToWindow(IStream* stream, HWND hwnd);
HRESULT RenderDwfToWindow(const wchar_t* filePath, HWND hwnd);
