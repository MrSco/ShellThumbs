#pragma once
#include <windows.h>
#include <objidl.h>

HRESULT RenderStepToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderStepStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderStepToWindow(const wchar_t* filePath, HWND hwnd);
HRESULT RenderStepStreamToWindow(IStream* stream, HWND hwnd);

HRESULT RenderIgesToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderIgesStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderIgesToWindow(const wchar_t* filePath, HWND hwnd);
HRESULT RenderIgesStreamToWindow(IStream* stream, HWND hwnd);
