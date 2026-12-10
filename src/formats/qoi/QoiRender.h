#pragma once
#include <windows.h>
#include <objidl.h>

HRESULT RenderQoiToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderQoiStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderQoiToWindow(const wchar_t* filePath, HWND hwnd);
HRESULT RenderQoiStreamToWindow(IStream* stream, HWND hwnd);
