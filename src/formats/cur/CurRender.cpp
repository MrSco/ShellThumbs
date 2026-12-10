// SPDX-License-Identifier: MIT
// CurRender.cpp: ShellThumbs thumbnail and preview renderer for cur formats.
#include "CurRender.h"
#include <windows.h>
#include <wincodec.h>
#include <shlwapi.h>
#include <wrl/client.h>
#include <vector>
#include <algorithm>

#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "msimg32.lib")

using Microsoft::WRL::ComPtr;

namespace ShellThumbs {

namespace {

ComPtr<IWICImagingFactory> GetWicFactory() {
    ComPtr<IWICImagingFactory> factory;
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
    return factory;
}

HRESULT DecodeCurFrameToBitmap(IWICBitmapSource* source, IWICImagingFactory* factory, UINT reqWidth, UINT reqHeight,
                               HBITMAP* outBitmap) {
    if (!source || !factory || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;

    UINT origW = 0, origH = 0;
    HRESULT hr = source->GetSize(&origW, &origH);
    if (FAILED(hr) || origW == 0 || origH == 0) return E_FAIL;

    UINT destW = origW;
    UINT destH = origH;
    if (reqWidth > 0 && reqHeight > 0 && (origW > reqWidth || origH > reqHeight)) {
        float scale = (std::min)(static_cast<float>(reqWidth) / origW, static_cast<float>(reqHeight) / origH);
        destW = (std::max)(1U, static_cast<UINT>(origW * scale));
        destH = (std::max)(1U, static_cast<UINT>(origH * scale));
    }

    ComPtr<IWICBitmapSource> finalSource = source;
    if (destW != origW || destH != origH) {
        ComPtr<IWICBitmapScaler> scaler;
        if (SUCCEEDED(factory->CreateBitmapScaler(&scaler))) {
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
    bi.bmiHeader.biWidth = static_cast<LONG>(destW);
    bi.bmiHeader.biHeight = -static_cast<LONG>(destH); // Top-down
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
    hr = converter->CopyPixels(nullptr, stride, bufSize, static_cast<BYTE*>(bits));
    if (FAILED(hr)) {
        DeleteObject(hBmp);
        return hr;
    }

    *outBitmap = hBmp;
    return S_OK;
}

UINT SelectBestFrame(IWICBitmapDecoder* decoder, UINT reqWidth, UINT reqHeight) {
    UINT count = 0;
    if (FAILED(decoder->GetFrameCount(&count)) || count <= 1) return 0;

    UINT bestIdx = 0;
    UINT bestDiff = 0xFFFFFFFF;
    UINT maxArea = 0;

    for (UINT i = 0; i < count; ++i) {
        ComPtr<IWICBitmapFrameDecode> frame;
        if (SUCCEEDED(decoder->GetFrame(i, &frame))) {
            UINT w = 0, h = 0;
            if (SUCCEEDED(frame->GetSize(&w, &h))) {
                if (reqWidth > 0 && reqHeight > 0) {
                    UINT diff = (w >= reqWidth ? (w - reqWidth) : (reqWidth - w)) +
                                (h >= reqHeight ? (h - reqHeight) : (reqHeight - h));
                    if (diff < bestDiff) {
                        bestDiff = diff;
                        bestIdx = i;
                    }
                } else {
                    UINT area = w * h;
                    if (area > maxArea) {
                        maxArea = area;
                        bestIdx = i;
                    }
                }
            }
        }
    }
    return bestIdx;
}

HRESULT RenderCurDecoderToBitmap(IWICBitmapDecoder* decoder, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!decoder || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;

    auto factory = GetWicFactory();
    if (!factory) return E_FAIL;

    UINT frameIdx = SelectBestFrame(decoder, width, height);
    ComPtr<IWICBitmapFrameDecode> frame;
    HRESULT hr = decoder->GetFrame(frameIdx, &frame);
    if (FAILED(hr) || !frame) return hr;

    return DecodeCurFrameToBitmap(frame.Get(), factory.Get(), width, height, outBitmap);
}

} // namespace

HRESULT RenderCurStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!stream || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;

    auto factory = GetWicFactory();
    if (!factory) return E_FAIL;

    LARGE_INTEGER zero{};
    stream->Seek(zero, STREAM_SEEK_SET, nullptr);

    ComPtr<IWICBitmapDecoder> decoder;
    HRESULT hr = factory->CreateDecoderFromStream(stream, nullptr, WICDecodeMetadataCacheOnDemand, &decoder);
    if (FAILED(hr) || !decoder) return hr;

    return RenderCurDecoderToBitmap(decoder.Get(), width, height, outBitmap);
}

HRESULT RenderCurToBitmap(LPCWSTR filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!filePath || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;

    auto factory = GetWicFactory();
    if (!factory) return E_FAIL;

    ComPtr<IWICBitmapDecoder> decoder;
    HRESULT hr =
        factory->CreateDecoderFromFilename(filePath, nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder);
    if (FAILED(hr) || !decoder) return hr;

    return RenderCurDecoderToBitmap(decoder.Get(), width, height, outBitmap);
}

HRESULT RenderCurStreamToWindow(IStream* stream, HWND hwnd) {
    if (!stream || !IsWindow(hwnd)) return E_INVALIDARG;

    HBITMAP bitmap = nullptr;
    HRESULT hr = RenderCurStreamToBitmap(stream, 0, 0, &bitmap);
    if (FAILED(hr) || !bitmap) return hr;

    RECT rc{};
    GetClientRect(hwnd, &rc);
    int width = rc.right - rc.left;
    int height = rc.bottom - rc.top;
    if (width <= 0 || height <= 0) {
        DeleteObject(bitmap);
        return S_OK;
    }

    HDC windowDc = GetDC(hwnd);
    HDC memoryDc = CreateCompatibleDC(windowDc);
    HGDIOBJ old = SelectObject(memoryDc, bitmap);

    BITMAP bm{};
    GetObjectW(bitmap, sizeof(bm), &bm);

    HBRUSH bgBrush = CreateSolidBrush(RGB(26, 29, 32));
    FillRect(windowDc, &rc, bgBrush);
    DeleteObject(bgBrush);

    float scale = (std::min)(static_cast<float>(width) / bm.bmWidth, static_cast<float>(height) / bm.bmHeight);
    int destW = static_cast<int>(bm.bmWidth * scale);
    int destH = static_cast<int>(bm.bmHeight * scale);
    int destX = (width - destW) / 2;
    int destY = (height - destH) / 2;

    BLENDFUNCTION bf{};
    bf.BlendOp = AC_SRC_OVER;
    bf.SourceConstantAlpha = 255;
    bf.AlphaFormat = AC_SRC_ALPHA;

    if (!AlphaBlend(windowDc, destX, destY, destW, destH, memoryDc, 0, 0, bm.bmWidth, bm.bmHeight, bf)) {
        SetStretchBltMode(windowDc, HALFTONE);
        StretchBlt(windowDc, destX, destY, destW, destH, memoryDc, 0, 0, bm.bmWidth, bm.bmHeight, SRCCOPY);
    }

    SelectObject(memoryDc, old);
    DeleteDC(memoryDc);
    ReleaseDC(hwnd, windowDc);
    DeleteObject(bitmap);
    return S_OK;
}

HRESULT RenderCurToWindow(LPCWSTR filePath, HWND hwnd) {
    if (!filePath || !IsWindow(hwnd)) return E_INVALIDARG;

    ComPtr<IStream> stream;
    HRESULT hr = SHCreateStreamOnFileEx(filePath, STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL, FALSE,
                                        nullptr, &stream);
    if (FAILED(hr)) return hr;

    return RenderCurStreamToWindow(stream.Get(), hwnd);
}

} // namespace ShellThumbs
