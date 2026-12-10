#pragma once
#include <windows.h>
#include <objidl.h>

HRESULT RenderPdfToBitmap(LPCWSTR filePath, IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderPdfToWindow(LPCWSTR filePath, IStream* stream, HWND parentHwnd);
