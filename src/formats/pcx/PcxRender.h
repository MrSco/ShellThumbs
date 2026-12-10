#pragma once
#include <windows.h>
#include <objidl.h>

HRESULT RenderPcxToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderPcxStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderPcxToWindow(const wchar_t* filePath, HWND hwnd);
HRESULT RenderPcxStreamToWindow(IStream* stream, HWND hwnd);
