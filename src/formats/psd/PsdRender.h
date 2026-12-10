#pragma once
#include <windows.h>
#include <objidl.h>

HRESULT RenderPsdToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderPsdStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderPsdToWindow(const wchar_t* filePath, HWND hwnd);
HRESULT RenderPsdStreamToWindow(IStream* stream, HWND hwnd);
