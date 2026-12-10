#pragma once
#include <windows.h>
#include <objidl.h>

HRESULT RenderC4dToBitmap(LPCWSTR filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderC4dStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderC4dToWindow(LPCWSTR filePath, HWND hwnd);
HRESULT RenderC4dStreamToWindow(IStream* stream, HWND hwnd);
