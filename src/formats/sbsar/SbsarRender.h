#pragma once
#include <windows.h>
#include <objidl.h>

HRESULT RenderSbsarToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderSbsarStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderSbsarToWindow(const wchar_t* filePath, HWND hwnd);
HRESULT RenderSbsarStreamToWindow(IStream* stream, HWND hwnd);
