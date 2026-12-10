#pragma once
#include <windows.h>
#include <objidl.h>

HRESULT RenderSvgToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap, bool transparentBg = false);
HRESULT RenderSvgToWindow(IStream* stream, HWND hwnd);
