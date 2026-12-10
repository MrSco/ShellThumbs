#pragma once
#include <windows.h>
#include <objidl.h>

HRESULT RenderGcodeToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderGcodeStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderGcodeToWindow(const wchar_t* filePath, HWND hwnd);
HRESULT RenderGcodeStreamToWindow(IStream* stream, HWND hwnd);

HRESULT RenderBgcodeToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderBgcodeStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderBgcodeToWindow(const wchar_t* filePath, HWND hwnd);
HRESULT RenderBgcodeStreamToWindow(IStream* stream, HWND hwnd);
