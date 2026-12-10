#pragma once
#include <windows.h>
#include <objidl.h>

HRESULT RenderWrlStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderWrlToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderWrlStreamToWindow(IStream* stream, HWND hwnd);
HRESULT RenderWrlToWindow(const wchar_t* filePath, HWND hwnd);
