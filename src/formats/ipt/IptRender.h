#pragma once
#include <windows.h>
#include <objidl.h>

HRESULT RenderIptToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderIptStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderIptToWindow(const wchar_t* filePath, HWND hwnd);
HRESULT RenderIptStreamToWindow(IStream* stream, HWND hwnd);
