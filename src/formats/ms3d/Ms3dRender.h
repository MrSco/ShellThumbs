#pragma once
#include <windows.h>
#include <objidl.h>

HRESULT RenderMs3dStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderMs3dToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderMs3dStreamToWindow(IStream* stream, HWND hwnd);
HRESULT RenderMs3dToWindow(const wchar_t* filePath, HWND hwnd);
