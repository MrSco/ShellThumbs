#pragma once
#include <windows.h>
#include <objidl.h>

HRESULT RenderRfaStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderRfaToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderRfaStreamToWindow(IStream* stream, HWND hwnd);
HRESULT RenderRfaToWindow(const wchar_t* filePath, HWND hwnd);
