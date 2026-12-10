#pragma once
#include <windows.h>
#include <objidl.h>

namespace ShellThumbs {

// Thumbnail generation for code files (produces 32-bit ARGB DIBSection)
HRESULT RenderCodeToBitmap(LPCWSTR filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderCodeStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);

// High-fidelity interactive preview handler window in File Explorer
HRESULT RenderCodeToWindow(LPCWSTR filePath, HWND parentHwnd);
HRESULT RenderCodeStreamToWindow(IStream* stream, HWND parentHwnd);

} // namespace ShellThumbs
