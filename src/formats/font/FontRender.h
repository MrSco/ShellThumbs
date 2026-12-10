#pragma once
#include <windows.h>
#include <objidl.h>

// TTF (TrueType Font)
HRESULT RenderTtfToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderTtfStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderTtfToWindow(const wchar_t* filePath, HWND hwnd);
HRESULT RenderTtfStreamToWindow(IStream* stream, HWND hwnd);

// OTF (OpenType Font)
HRESULT RenderOtfToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderOtfStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderOtfToWindow(const wchar_t* filePath, HWND hwnd);
HRESULT RenderOtfStreamToWindow(IStream* stream, HWND hwnd);
