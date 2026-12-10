#pragma once
#include <windows.h>
#include <objidl.h>

HRESULT RenderGifToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderGifStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderGifToWindow(const wchar_t* filePath, IStream* stream, HWND hwnd);
