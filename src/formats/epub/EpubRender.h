#pragma once
#include <windows.h>
#include <objidl.h>

HRESULT RenderEpubToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderEpubStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderEpubToWindow(const wchar_t* filePath, HWND hwnd);
HRESULT RenderEpubStreamToWindow(IStream* stream, HWND hwnd);
