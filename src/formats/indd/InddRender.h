#pragma once
#include <windows.h>
#include <objidl.h>

HRESULT RenderInddToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderInddStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderInddToWindow(const wchar_t* filePath, HWND hwnd);
HRESULT RenderInddStreamToWindow(IStream* stream, HWND hwnd);

// IDML shares the same implementation (IDML = ZIP-based InDesign Markup Language)
HRESULT RenderIdmlToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderIdmlStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderIdmlToWindow(const wchar_t* filePath, HWND hwnd);
HRESULT RenderIdmlStreamToWindow(IStream* stream, HWND hwnd);
