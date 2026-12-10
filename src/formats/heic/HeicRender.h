#pragma once
#include <windows.h>
#include <objidl.h>

HRESULT RenderHeicToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderHeicStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderHeicToWindow(const wchar_t* filePath, HWND hwnd);
HRESULT RenderHeicStreamToWindow(IStream* stream, HWND hwnd);
