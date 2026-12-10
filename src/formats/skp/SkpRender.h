#pragma once
#include <windows.h>
#include <objidl.h>

HRESULT RenderSkpToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderSkpStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderSkpToWindow(const wchar_t* filePath, HWND hwnd);
HRESULT RenderSkpStreamToWindow(IStream* stream, HWND hwnd);
