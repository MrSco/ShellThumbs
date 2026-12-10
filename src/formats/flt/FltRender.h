#pragma once
#include <windows.h>
#include <objidl.h>

HRESULT RenderFltStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderFltToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderFltStreamToWindow(IStream* stream, HWND hwnd);
HRESULT RenderFltToWindow(const wchar_t* filePath, HWND hwnd);
