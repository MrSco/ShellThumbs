#pragma once
#include <windows.h>
#include <objidl.h>

HRESULT RenderMaxToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderMaxStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderMaxToWindow(const wchar_t* filePath, HWND hwnd);
HRESULT RenderMaxStreamToWindow(IStream* stream, HWND hwnd);
