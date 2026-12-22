// SPDX-License-Identifier: MIT
// GifRender.cpp: ShellThumbs thumbnail and preview renderer for gif formats.
#include "GifRender.h"
#include <wincodec.h>
#include <shlwapi.h>
#include <wrl/client.h>
#include <vector>
#include <memory>
#include <algorithm>
#include <cstring>

#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")

using Microsoft::WRL::ComPtr;

namespace {

static const wchar_t* GIF_PREVIEW_WINDOW_CLASS = L"ShellThumbsGifPreviewWindowClass";

struct GifFrame {
    HBITMAP hBitmap{nullptr};
    UINT delayMs{100};
    int width{0};
    int height{0};
};

struct GifPreviewState {
    std::vector<GifFrame> frames;
    UINT currentFrame{0};
    HBRUSH bgBrush{nullptr};

    GifPreviewState() { bgBrush = CreateSolidBrush(RGB(24, 24, 24)); }

    ~GifPreviewState() {
        for (auto& f : frames) {
            if (f.hBitmap) {
                DeleteObject(f.hBitmap);
                f.hBitmap = nullptr;
            }
        }
        if (bgBrush) {
            DeleteObject(bgBrush);
            bgBrush = nullptr;
        }
    }
};

static void PaintGifState(HWND hwnd, HDC hdc, GifPreviewState* state) {
    if (!state || state->frames.empty()) return;

    RECT rc;
    GetClientRect(hwnd, &rc);
    int clientW = rc.right - rc.left;
    int clientH = rc.bottom - rc.top;

    if (clientW <= 0 || clientH <= 0) return;

    HDC memDC = CreateCompatibleDC(hdc);
    HBITMAP memBmp = CreateCompatibleBitmap(hdc, clientW, clientH);
    HGDIOBJ oldMemBmp = SelectObject(memDC, memBmp);

    FillRect(memDC, &rc, state->bgBrush);

    const auto& curFrame = state->frames[state->currentFrame];
    if (curFrame.hBitmap && curFrame.width > 0 && curFrame.height > 0) {
        HDC frameDC = CreateCompatibleDC(hdc);
        HGDIOBJ oldFrameBmp = SelectObject(frameDC, curFrame.hBitmap);

        float scale = (std::min)((float)clientW / (float)curFrame.width, (float)clientH / (float)curFrame.height);
        int drawW = (std::max)(1, (int)(curFrame.width * scale));
        int drawH = (std::max)(1, (int)(curFrame.height * scale));
        int dstX = (clientW - drawW) / 2;
        int dstY = (clientH - drawH) / 2;

        SetStretchBltMode(memDC, HALFTONE);
        SetBrushOrgEx(memDC, 0, 0, nullptr);
        StretchBlt(memDC, dstX, dstY, drawW, drawH, frameDC, 0, 0, curFrame.width, curFrame.height, SRCCOPY);

        SelectObject(frameDC, oldFrameBmp);
        DeleteDC(frameDC);
    }

    BitBlt(hdc, 0, 0, clientW, clientH, memDC, 0, 0, SRCCOPY);
    SelectObject(memDC, oldMemBmp);
    DeleteObject(memBmp);
    DeleteDC(memDC);
}

LRESULT CALLBACK GifPreviewWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    GifPreviewState* state = (GifPreviewState*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);

    switch (msg) {
    case WM_CREATE: {
        CREATESTRUCTW* cs = (CREATESTRUCTW*)lp;
        state = (GifPreviewState*)cs->lpCreateParams;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)state);

        if (state && state->frames.size() > 1) {
            UINT delay = state->frames[0].delayMs;
            SetTimer(hwnd, 1, delay, nullptr);
        }
        return 0;
    }

    case WM_TIMER: {
        if (wp == 1 && state && state->frames.size() > 1) {
            KillTimer(hwnd, 1);
            state->currentFrame = (state->currentFrame + 1) % state->frames.size();
            InvalidateRect(hwnd, nullptr, FALSE);

            UINT nextDelay = state->frames[state->currentFrame].delayMs;
            SetTimer(hwnd, 1, nextDelay, nullptr);
        }
        return 0;
    }

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        PaintGifState(hwnd, hdc, state);
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_PRINTCLIENT: {
        HDC hdc = (HDC)wp;
        PaintGifState(hwnd, hdc, state);
        return 0;
    }

    case WM_SIZE: {
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }

    case WM_DESTROY: {
        KillTimer(hwnd, 1);
        if (state) {
            delete state;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        }
        return 0;
    }
    }

    return DefWindowProcW(hwnd, msg, wp, lp);
}

static HRESULT DecodeWicFrameToBitmap(IWICImagingFactory* factory, IWICBitmapSource* source, UINT reqWidth,
                                      UINT reqHeight, HBITMAP* outBitmap, int* outW = nullptr, int* outH = nullptr) {
    if (!factory || !source || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;

    UINT origW = 0, origH = 0;
    HRESULT hr = source->GetSize(&origW, &origH);
    if (FAILED(hr) || origW == 0 || origH == 0) return E_FAIL;

    UINT destW = origW;
    UINT destH = origH;
    if (reqWidth > 0 && reqHeight > 0) {
        float scale = (std::min)((float)reqWidth / origW, (float)reqHeight / origH);
        destW = (UINT)(std::max)(1, (int)(origW * scale));
        destH = (UINT)(std::max)(1, (int)(origH * scale));
    }

    ComPtr<IWICBitmapSource> finalSource = source;
    if (destW != origW || destH != origH) {
        ComPtr<IWICBitmapScaler> scaler;
        hr = factory->CreateBitmapScaler(&scaler);
        if (SUCCEEDED(hr)) {
            if (SUCCEEDED(scaler->Initialize(source, destW, destH, WICBitmapInterpolationModeHighQualityCubic))) {
                finalSource = scaler;
            }
        }
    }

    ComPtr<IWICFormatConverter> converter;
    hr = factory->CreateFormatConverter(&converter);
    if (FAILED(hr)) return hr;

    hr = converter->Initialize(finalSource.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.0f,
                               WICBitmapPaletteTypeCustom);
    if (FAILED(hr)) return hr;

    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = (LONG)destW;
    bi.bmiHeader.biHeight = -(LONG)destH; // Top-down DIB
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HDC screenDc = GetDC(nullptr);
    HBITMAP hBmp = CreateDIBSection(screenDc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screenDc);

    if (!hBmp || !bits) {
        if (hBmp) DeleteObject(hBmp);
        return E_FAIL;
    }

    UINT stride = destW * 4;
    UINT bufSize = stride * destH;
    hr = converter->CopyPixels(nullptr, stride, bufSize, (BYTE*)bits);
    if (FAILED(hr)) {
        DeleteObject(hBmp);
        return hr;
    }

    // Ensure opaque alpha for thumbnail generation
    DWORD* px = (DWORD*)bits;
    size_t count = (size_t)destW * (size_t)destH;
    for (size_t i = 0; i < count; ++i) {
        if ((px[i] & 0xFF000000) == 0) {
            px[i] = 0xFFFFFFFF; // White for transparent GIF background
        } else {
            px[i] |= 0xFF000000;
        }
    }

    if (outW) *outW = (int)destW;
    if (outH) *outH = (int)destH;
    *outBitmap = hBmp;
    return S_OK;
}

} // namespace

HRESULT RenderGifStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!stream || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;

    LARGE_INTEGER zero{};
    stream->Seek(zero, STREAM_SEEK_SET, nullptr);

    ComPtr<IWICImagingFactory> factory;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
    if (FAILED(hr)) return hr;

    ComPtr<IWICBitmapDecoder> decoder;
    hr = factory->CreateDecoderFromStream(stream, nullptr, WICDecodeMetadataCacheOnDemand, &decoder);
    if (FAILED(hr)) return hr;

    ComPtr<IWICBitmapFrameDecode> frame;
    hr = decoder->GetFrame(0, &frame);
    if (FAILED(hr)) return hr;

    return DecodeWicFrameToBitmap(factory.Get(), frame.Get(), width, height, outBitmap);
}

HRESULT RenderGifToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!filePath || !*filePath || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;

    IStream* stream = nullptr;
    HRESULT hr = SHCreateStreamOnFileEx(filePath, STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL, FALSE,
                                        nullptr, &stream);
    if (FAILED(hr)) return hr;

    hr = RenderGifStreamToBitmap(stream, width, height, outBitmap);
    stream->Release();
    return hr;
}

HRESULT RenderGifToWindow(const wchar_t* filePath, IStream* inStream, HWND hwnd) {
    if ((!filePath || !*filePath) && !inStream) return E_INVALIDARG;
    if (!IsWindow(hwnd)) return E_INVALIDARG;

    ComPtr<IStream> stream;
    if (inStream) {
        stream = inStream;
        LARGE_INTEGER zero{};
        stream->Seek(zero, STREAM_SEEK_SET, nullptr);
    } else {
        IStream* fileStream = nullptr;
        if (SUCCEEDED(SHCreateStreamOnFileEx(filePath, STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL, FALSE,
                                             nullptr, &fileStream))) {
            stream.Attach(fileStream);
        }
    }

    if (!stream) return E_FAIL;

    ComPtr<IWICImagingFactory> factory;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
    if (FAILED(hr)) return hr;

    ComPtr<IWICBitmapDecoder> decoder;
    hr = factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder);
    if (FAILED(hr)) return hr;

    UINT frameCount = 0;
    hr = decoder->GetFrameCount(&frameCount);
    if (FAILED(hr) || frameCount == 0) return E_FAIL;

    // Determine global screen dimensions from GIF decoder metadata or fallback to frame 0
    UINT globalW = 0, globalH = 0;
    ComPtr<IWICMetadataQueryReader> decMeta;
    if (SUCCEEDED(decoder->GetMetadataQueryReader(&decMeta))) {
        PROPVARIANT prop;
        PropVariantInit(&prop);
        if (SUCCEEDED(decMeta->GetMetadataByName(L"/logscrdesc/Width", &prop)) && prop.vt == VT_UI2) {
            globalW = prop.uiVal;
        }
        PropVariantClear(&prop);
        if (SUCCEEDED(decMeta->GetMetadataByName(L"/logscrdesc/Height", &prop)) && prop.vt == VT_UI2) {
            globalH = prop.uiVal;
        }
        PropVariantClear(&prop);
    }

    if (globalW == 0 || globalH == 0) {
        ComPtr<IWICBitmapFrameDecode> f0;
        if (SUCCEEDED(decoder->GetFrame(0, &f0))) {
            f0->GetSize(&globalW, &globalH);
        }
    }
    // The size comes from the file: at most 100 million pixels, and as many frames as fit in 512 MB
    const uint64_t canvasPixels = (uint64_t)globalW * globalH;
    if (canvasPixels == 0 || canvasPixels > 100000000) return E_FAIL;

    RECT rcClient{};
    GetClientRect(hwnd, &rcClient);
    int previewW = rcClient.right - rcClient.left;
    int previewH = rcClient.bottom - rcClient.top;
    if (previewW <= 0) previewW = 400;
    if (previewH <= 0) previewH = 400;

    // Limit maximum loaded preview frames to 64 to conserve memory
    UINT maxFrames = (UINT)(std::min<uint64_t>)((std::min)(64U, frameCount), (128ull << 20) / canvasPixels);
    auto state = std::make_unique<GifPreviewState>();
    state->frames.reserve(maxFrames);

    // Frame accumulation canvas (initialized with dark background 0xFF181818)
    std::vector<uint32_t> canvas((size_t)globalW * (size_t)globalH, 0xFF181818);
    std::vector<uint32_t> prevCanvas = canvas;
    UINT prevDisposal = 0;
    UINT prevLeft = 0, prevTop = 0, prevW = 0, prevH = 0;

    for (UINT i = 0; i < maxFrames; ++i) {
        ComPtr<IWICBitmapFrameDecode> frame;
        if (FAILED(decoder->GetFrame(i, &frame))) continue;

        UINT frameW = 0, frameH = 0;
        frame->GetSize(&frameW, &frameH);
        if (frameW == 0 || frameH == 0) continue;

        UINT left = 0, top = 0;
        UINT delayMs = 100;
        UINT disposal = 1; // Default: do not dispose (keep canvas)

        ComPtr<IWICMetadataQueryReader> meta;
        if (SUCCEEDED(frame->GetMetadataQueryReader(&meta))) {
            PROPVARIANT prop;
            PropVariantInit(&prop);
            if (SUCCEEDED(meta->GetMetadataByName(L"/imgdesc/Left", &prop)) && prop.vt == VT_UI2) {
                left = prop.uiVal;
            }
            PropVariantClear(&prop);
            if (SUCCEEDED(meta->GetMetadataByName(L"/imgdesc/Top", &prop)) && prop.vt == VT_UI2) {
                top = prop.uiVal;
            }
            PropVariantClear(&prop);
            if (SUCCEEDED(meta->GetMetadataByName(L"/grctlext/Delay", &prop)) && prop.vt == VT_UI2) {
                UINT d = (UINT)prop.uiVal * 10; // 1/100 s to ms
                if (d >= 20) delayMs = d;
            }
            PropVariantClear(&prop);
            if (SUCCEEDED(meta->GetMetadataByName(L"/grctlext/Disposal", &prop)) && prop.vt == VT_UI1) {
                disposal = prop.bVal;
            }
            PropVariantClear(&prop);
        }

        // Apply disposal of previous frame before rendering current frame
        if (i > 0) {
            if (prevDisposal == 2) {
                // Restore to background
                for (UINT py = 0; py < prevH; ++py) {
                    UINT cy = prevTop + py;
                    if (cy >= globalH) break;
                    for (UINT px = 0; px < prevW; ++px) {
                        UINT cx = prevLeft + px;
                        if (cx >= globalW) break;
                        canvas[(size_t)cy * globalW + cx] = 0xFF181818;
                    }
                }
            } else if (prevDisposal == 3) {
                // Restore to previous canvas
                canvas = prevCanvas;
            }
        }

        // If current frame requests restore-to-previous, save current canvas
        if (disposal == 3) {
            prevCanvas = canvas;
        }

        // Convert sub-frame pixels to 32bpp BGRA
        ComPtr<IWICFormatConverter> conv;
        if (FAILED(factory->CreateFormatConverter(&conv))) continue;
        if (FAILED(conv->Initialize(frame.Get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0.0f,
                                    WICBitmapPaletteTypeCustom)))
            continue;

        if ((uint64_t)frameW * frameH > 100000000) continue;
        std::vector<uint32_t> subPixels((size_t)frameW * (size_t)frameH);
        if (FAILED(conv->CopyPixels(nullptr, frameW * 4, frameW * 4 * frameH, (BYTE*)subPixels.data()))) continue;

        // Composite sub-frame onto the global canvas at (left, top)
        for (UINT py = 0; py < frameH; ++py) {
            UINT cy = top + py;
            if (cy >= globalH) break;
            for (UINT px = 0; px < frameW; ++px) {
                UINT cx = left + px;
                if (cx >= globalW) break;
                uint32_t src = subPixels[(size_t)py * frameW + px];
                uint8_t a = (src >> 24) & 0xFF;
                if (a > 0) {
                    canvas[(size_t)cy * globalW + cx] = 0xFF000000 | (src & 0x00FFFFFF);
                }
            }
        }

        prevDisposal = disposal;
        prevLeft = left;
        prevTop = top;
        prevW = frameW;
        prevH = frameH;

        // Create HBITMAP from the fully composed canvas
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = (LONG)globalW;
        bi.bmiHeader.biHeight = -(LONG)globalH; // top-down
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;

        void* bits = nullptr;
        HDC screenDc = GetDC(nullptr);
        HBITMAP hBmp = CreateDIBSection(screenDc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        ReleaseDC(nullptr, screenDc);

        if (hBmp && bits) {
            memcpy(bits, canvas.data(), (size_t)globalW * (size_t)globalH * 4);
            GifFrame gf{};
            gf.hBitmap = hBmp;
            gf.width = (int)globalW;
            gf.height = (int)globalH;
            gf.delayMs = delayMs;
            state->frames.push_back(gf);
        }
    }

    if (state->frames.empty()) return E_FAIL;

    HINSTANCE hInst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = GifPreviewWndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = GIF_PREVIEW_WINDOW_CLASS;
    RegisterClassExW(&wc);

    HWND child =
        CreateWindowExW(0, GIF_PREVIEW_WINDOW_CLASS, L"", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 0,
                        0, previewW, previewH, hwnd, nullptr, hInst, state.get());

    if (!child) return HRESULT_FROM_WIN32(GetLastError());

    state.release(); // Ownership transferred to window GWLP_USERDATA
    return S_OK;
}
