#pragma once
#include <windows.h>
#include <objidl.h>

namespace ShellThumbs {

// Render LightBurn format (.lbrn, .lbrn2)
HRESULT RenderLightBurnStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderLightBurnToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderLightBurnStreamToWindow(IStream* stream, HWND hwnd);
HRESULT RenderLightBurnToWindow(const wchar_t* filePath, HWND hwnd);

// Render Paint.NET format (.pdn)
HRESULT RenderPdnStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderPdnToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderPdnStreamToWindow(IStream* stream, HWND hwnd);
HRESULT RenderPdnToWindow(const wchar_t* filePath, HWND hwnd);

// Render Affinity format (.afdesign, .afphoto, .afpub)
HRESULT RenderAffinityStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderAffinityToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderAffinityStreamToWindow(IStream* stream, HWND hwnd);
HRESULT RenderAffinityToWindow(const wchar_t* filePath, HWND hwnd);

// Render Clip Studio Paint format (.clip)
HRESULT RenderClipStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderClipToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderClipStreamToWindow(IStream* stream, HWND hwnd);
HRESULT RenderClipToWindow(const wchar_t* filePath, HWND hwnd);

// Render Resin 3D Printer formats (.ctb, .cbddlp, .photon, .pwmx, .pwma, .pws, .goo)
HRESULT RenderResinStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderResinToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderResinStreamToWindow(IStream* stream, HWND hwnd);
HRESULT RenderResinToWindow(const wchar_t* filePath, HWND hwnd);

// Render Vectric VCarve / Aspire formats (.crv, .crv3d)
HRESULT RenderVectricStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderVectricToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderVectricStreamToWindow(IStream* stream, HWND hwnd);
HRESULT RenderVectricToWindow(const wchar_t* filePath, HWND hwnd);

} // namespace ShellThumbs
