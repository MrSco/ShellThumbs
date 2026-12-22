#pragma once
#include <windows.h>
#include <objidl.h>

HRESULT RenderStepToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderStepStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderStepToWindow(const wchar_t* filePath, HWND hwnd);
HRESULT RenderStepStreamToWindow(IStream* stream, HWND hwnd);

namespace mp {
struct LoadedModel;
}
// Without faces there are only edges to show, which RenderStep* draws.
bool StepHasFaces(const char* data, size_t size);
// The solids of a STEP file, each part in its place in the assembly and in its own colour, in millimetres.
// False when none of its faces can be drawn.
bool ReadStepModel(const char* data, size_t size, mp::LoadedModel& out);

HRESULT RenderIgesToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderIgesStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderIgesToWindow(const wchar_t* filePath, HWND hwnd);
HRESULT RenderIgesStreamToWindow(IStream* stream, HWND hwnd);
