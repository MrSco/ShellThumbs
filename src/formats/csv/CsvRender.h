#pragma once
#include <windows.h>
#include <objidl.h>

namespace ShellThumbs {

// High-fidelity interactive WinUI/Fluent styled Table Preview Handlers for CSV & TSV
HRESULT RenderCsvToWindow(LPCWSTR filePath, HWND parentHwnd);
HRESULT RenderCsvStreamToWindow(IStream* stream, HWND parentHwnd);
HRESULT RenderTsvToWindow(LPCWSTR filePath, HWND parentHwnd);
HRESULT RenderTsvStreamToWindow(IStream* stream, HWND parentHwnd);

// High-DPI Fluent Spreadsheet Card Thumbnails for CSV & TSV
HRESULT RenderCsvToBitmap(LPCWSTR filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderCsvStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderTsvToBitmap(LPCWSTR filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderTsvStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);

} // namespace ShellThumbs
