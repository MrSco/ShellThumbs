#pragma once
#include <windows.h>
#include <objidl.h>

HRESULT RenderCdrToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderCdrStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderCdrToWindow(const wchar_t* filePath, HWND hwnd);
HRESULT RenderCdrStreamToWindow(IStream* stream, HWND hwnd);
