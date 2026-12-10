#pragma once
#include <windows.h>
#include <objidl.h>

HRESULT RenderF3dToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderF3dStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderF3dToWindow(const wchar_t* filePath, HWND hwnd);
HRESULT RenderF3dStreamToWindow(IStream* stream, HWND hwnd);
