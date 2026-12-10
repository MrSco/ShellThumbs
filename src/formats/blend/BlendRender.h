#pragma once
#include <windows.h>
#include <objidl.h>

namespace ShellThumbs {

// Extracts and renders embedded Blender thumbnail to HBITMAP
HRESULT RenderBlendToBitmap(IStream* stream, int width, int height, HBITMAP* phbmp);

// Renders Blender preview to a window
HRESULT RenderBlendToWindow(IStream* stream, HWND hwnd, const RECT& rc);

} // namespace ShellThumbs
