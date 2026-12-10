#pragma once
#include <windows.h>
#include <objidl.h>

HRESULT RenderKraToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderKraStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderKraToWindow(const wchar_t* filePath, HWND hwnd);
HRESULT RenderKraStreamToWindow(IStream* stream, HWND hwnd);
