#pragma once
#include <windows.h>
#include <objidl.h>

namespace ShellThumbs {

// High-fidelity interactive WinUI-styled Markdown Preview Handler
HRESULT RenderMarkdownToWindow(LPCWSTR filePath, HWND parentHwnd);
HRESULT RenderMarkdownStreamToWindow(IStream* stream, HWND parentHwnd);

} // namespace ShellThumbs
