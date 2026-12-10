#pragma once
#include <windows.h>
#include <objidl.h>

// EPS (Encapsulated PostScript)
HRESULT RenderEpsToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderEpsStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderEpsToWindow(const wchar_t* filePath, HWND hwnd);
HRESULT RenderEpsStreamToWindow(IStream* stream, HWND hwnd);

// AI (Adobe Illustrator)
HRESULT RenderAiToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderAiStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderAiToWindow(const wchar_t* filePath, HWND hwnd);
HRESULT RenderAiStreamToWindow(IStream* stream, HWND hwnd);
