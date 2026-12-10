#pragma once
#include <windows.h>
#include <objidl.h>

HRESULT Render3dmToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT Render3dmStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT Render3dmToWindow(const wchar_t* filePath, HWND hwnd);
HRESULT Render3dmStreamToWindow(IStream* stream, HWND hwnd);
