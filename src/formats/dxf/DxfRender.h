#pragma once
#include <windows.h>
#include <objidl.h>

HRESULT RenderDxfToBitmap(LPCWSTR filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderDxfStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderDxfToWindow(LPCWSTR filePath, HWND hwnd);
HRESULT RenderDxfStreamToWindow(IStream* stream, HWND hwnd);
