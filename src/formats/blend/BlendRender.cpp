// SPDX-License-Identifier: MIT
// BlendRender.cpp: ShellThumbs thumbnail and preview renderer for blend formats.
#include "BlendRender.h"
#include <vector>
#include <cstdint>
#include <cstring>
#include <wincodec.h>
#include <wrl/client.h>
#include <shlwapi.h>
#include "../../../third_party/zstd/zstd.h"

extern "C" {
#include "../model3d/puff.h"
}

#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "msimg32.lib")

using Microsoft::WRL::ComPtr;

namespace ShellThumbs {

namespace {

// Helper to decode PNG buffer using WIC
HRESULT DecodePngToHBitmap(const uint8_t* data, size_t size, HBITMAP* phbmp) {
    if (!data || size < 8 || !phbmp) return E_INVALIDARG;

    ComPtr<IWICImagingFactory> factory;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
    if (FAILED(hr)) return hr;

    ComPtr<IWICStream> wicStream;
    hr = factory->CreateStream(&wicStream);
    if (FAILED(hr)) return hr;

    hr = wicStream->InitializeFromMemory(const_cast<BYTE*>(data), static_cast<DWORD>(size));
    if (FAILED(hr)) return hr;

    ComPtr<IWICBitmapDecoder> decoder;
    hr = factory->CreateDecoderFromStream(wicStream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder);
    if (FAILED(hr)) return hr;

    ComPtr<IWICBitmapFrameDecode> frame;
    hr = decoder->GetFrame(0, &frame);
    if (FAILED(hr)) return hr;

    ComPtr<IWICFormatConverter> converter;
    hr = factory->CreateFormatConverter(&converter);
    if (FAILED(hr)) return hr;

    hr = converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.0f,
                               WICBitmapPaletteTypeCustom);
    if (FAILED(hr)) return hr;

    UINT w = 0, h = 0;
    hr = converter->GetSize(&w, &h);
    if (FAILED(hr) || w == 0 || h == 0) return E_FAIL;

    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = static_cast<LONG>(w);
    bmi.bmiHeader.biHeight = -static_cast<LONG>(h); // Top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* pBits = nullptr;
    HBITMAP hbmp = CreateDIBSection(nullptr, &bmi, DIB_RGB_COLORS, &pBits, nullptr, 0);
    if (!hbmp || !pBits) return E_OUTOFMEMORY;

    const UINT stride = w * 4;
    const UINT bufSize = stride * h;
    hr = converter->CopyPixels(nullptr, stride, bufSize, static_cast<BYTE*>(pBits));
    if (FAILED(hr)) {
        DeleteObject(hbmp);
        return hr;
    }

    *phbmp = hbmp;
    return S_OK;
}

// Read up to maxBytes from IStream into a vector
bool ReadStreamBytes(IStream* stream, std::vector<uint8_t>& out, size_t maxBytes = 16 * 1024 * 1024) {
    if (!stream) return false;

    LARGE_INTEGER liZero = {};
    stream->Seek(liZero, STREAM_SEEK_SET, nullptr);

    STATSTG stg = {};
    ULONG toRead = static_cast<ULONG>(maxBytes);
    if (SUCCEEDED(stream->Stat(&stg, STATFLAG_NONAME)) && stg.cbSize.QuadPart > 0) {
        if (stg.cbSize.QuadPart < maxBytes) {
            toRead = static_cast<ULONG>(stg.cbSize.QuadPart);
        }
    }

    out.resize(toRead);
    ULONG totalRead = 0;
    while (totalRead < toRead) {
        ULONG chunk = 0;
        HRESULT hr = stream->Read(out.data() + totalRead, toRead - totalRead, &chunk);
        if (FAILED(hr) || chunk == 0) break;
        totalRead += chunk;
    }

    out.resize(totalRead);
    return !out.empty();
}

} // namespace

HRESULT RenderBlendToBitmap(IStream* stream, int /*width*/, int /*height*/, HBITMAP* phbmp) {
    if (!stream || !phbmp) return E_INVALIDARG;
    *phbmp = nullptr;

    std::vector<uint8_t> rawData;
    if (!ReadStreamBytes(stream, rawData, 32 * 1024 * 1024)) {
        return E_FAIL;
    }

    const uint8_t* pData = rawData.data();
    size_t dataSize = rawData.size();
    if (dataSize < 12) return E_FAIL;

    std::vector<uint8_t> decompressed;

    // Check compression type
    // 1. Zstandard magic: 0xFD2FB528 (little-endian: 0x28, 0xB5, 0x2F, 0xFD)
    if (dataSize >= 4 && pData[0] == 0x28 && pData[1] == 0xB5 && pData[2] == 0x2F && pData[3] == 0xFD) {
        size_t maxDecomp = 16 * 1024 * 1024; // 16 MB is plenty for header + thumbnail
        decompressed.resize(maxDecomp);
        size_t dSize = ZSTD_decompress(decompressed.data(), maxDecomp, pData, dataSize);
        if (ZSTD_isError(dSize) || dSize < 12) {
            return E_FAIL;
        }
        decompressed.resize(dSize);
        pData = decompressed.data();
        dataSize = decompressed.size();
    }
    // 2. Gzip magic: 0x1F, 0x8B
    else if (dataSize >= 10 && pData[0] == 0x1F && pData[1] == 0x8B) {
        // Skip gzip header (minimum 10 bytes)
        size_t gzHeaderSize = 10;
        uint8_t flg = pData[3];
        if (flg & 4) { // FEXTRA
            if (gzHeaderSize + 2 <= dataSize) {
                uint16_t xlen = pData[gzHeaderSize] | (pData[gzHeaderSize + 1] << 8);
                gzHeaderSize += 2 + xlen;
            }
        }
        if (flg & 8) { // FNAME
            while (gzHeaderSize < dataSize && pData[gzHeaderSize] != 0)
                gzHeaderSize++;
            gzHeaderSize++;
        }
        if (flg & 16) { // FCOMMENT
            while (gzHeaderSize < dataSize && pData[gzHeaderSize] != 0)
                gzHeaderSize++;
            gzHeaderSize++;
        }
        if (flg & 2) gzHeaderSize += 2; // FHCRC

        if (gzHeaderSize < dataSize) {
            unsigned long destLen = 16 * 1024 * 1024;
            decompressed.resize(destLen);
            unsigned long srcLen = static_cast<unsigned long>(dataSize - gzHeaderSize);
            int puffRet = puff(decompressed.data(), &destLen, pData + gzHeaderSize, &srcLen);
            if (puffRet == 0 && destLen >= 12) {
                decompressed.resize(destLen);
                pData = decompressed.data();
                dataSize = decompressed.size();
            }
        }
    }

    // Must start with BLENDER
    if (dataSize < 12 || memcmp(pData, "BLENDER", 7) != 0) {
        return E_FAIL;
    }

    // Search for 'TEST' block in the decompressed stream
    // In Blender files, TEST block is written within the first 1-2 MB
    const size_t searchLimit = (dataSize > 4 * 1024 * 1024) ? (4 * 1024 * 1024) : dataSize;
    size_t testOffset = static_cast<size_t>(-1);

    for (size_t i = 7; i + 4 <= searchLimit; ++i) {
        if (pData[i] == 'T' && pData[i + 1] == 'E' && pData[i + 2] == 'S' && pData[i + 3] == 'T') {
            testOffset = i;
            break;
        }
    }

    if (testOffset == static_cast<size_t>(-1)) {
        return E_FAIL;
    }

    // 1. Check if embedded PNG exists within 64 bytes of TEST block
    for (size_t i = testOffset; i + 8 <= testOffset + 64 && i + 8 <= dataSize; ++i) {
        if (pData[i] == 0x89 && pData[i + 1] == 'P' && pData[i + 2] == 'N' && pData[i + 3] == 'G') {
            size_t pngSize = dataSize - i;
            return DecodePngToHBitmap(pData + i, pngSize, phbmp);
        }
    }

    // 2. Check for raw RGBA buffer
    // Candidate offsets for (width, height) following 'TEST':
    // - Blender 5+ (32-byte BHead): testOffset + 32
    // - Blender 64-bit (24-byte BHead): testOffset + 24
    // - Blender 32-bit (20-byte BHead): testOffset + 20
    const size_t candidateOffsets[] = {testOffset + 32, testOffset + 24, testOffset + 20};

    for (size_t off : candidateOffsets) {
        if (off + 8 > dataSize) continue;

        uint32_t w = 0, h = 0;
        memcpy(&w, pData + off, 4);
        memcpy(&h, pData + off + 4, 4);

        if (w >= 16 && w <= 4096 && h >= 16 && h <= 4096) {
            uint64_t pixelBytes = static_cast<uint64_t>(w) * h * 4;
            if (off + 8 + pixelBytes <= dataSize) {
                // Valid thumbnail pixel data located!
                const uint8_t* srcPixels = pData + off + 8;

                BITMAPINFO bmi = {};
                bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                bmi.bmiHeader.biWidth = static_cast<LONG>(w);
                // Blender's pixel buffer is bottom-up (OpenGL coordinate origin).
                // Positive biHeight in Windows DIB creates a native bottom-up bitmap!
                bmi.bmiHeader.biHeight = static_cast<LONG>(h);
                bmi.bmiHeader.biPlanes = 1;
                bmi.bmiHeader.biBitCount = 32;
                bmi.bmiHeader.biCompression = BI_RGB;

                void* pBits = nullptr;
                HBITMAP hbmp = CreateDIBSection(nullptr, &bmi, DIB_RGB_COLORS, &pBits, nullptr, 0);
                if (!hbmp || !pBits) return E_OUTOFMEMORY;

                // Blender stores RGBA. Windows DIB uses BGRA.
                uint8_t* dst = static_cast<uint8_t*>(pBits);
                for (uint32_t i = 0; i < w * h; ++i) {
                    uint32_t idx = i * 4;
                    dst[idx + 0] = srcPixels[idx + 2]; // B
                    dst[idx + 1] = srcPixels[idx + 1]; // G
                    dst[idx + 2] = srcPixels[idx + 0]; // R
                    dst[idx + 3] = srcPixels[idx + 3]; // A
                }

                *phbmp = hbmp;
                return S_OK;
            }
        }
    }

    return E_FAIL;
}

HRESULT RenderBlendToWindow(IStream* stream, HWND hwnd, const RECT& rc) {
    if (!stream || !hwnd) return E_INVALIDARG;

    int width = rc.right - rc.left;
    int height = rc.bottom - rc.top;
    if (width <= 0 || height <= 0) return E_INVALIDARG;

    HBITMAP hbmp = nullptr;
    HRESULT hr = RenderBlendToBitmap(stream, width, height, &hbmp);
    if (FAILED(hr) || !hbmp) return hr;

    BITMAP bm = {};
    GetObject(hbmp, sizeof(BITMAP), &bm);

    HDC hdc = GetDC(hwnd);
    if (!hdc) {
        DeleteObject(hbmp);
        return E_FAIL;
    }

    HDC memDC = CreateCompatibleDC(hdc);
    HBITMAP oldBmp = static_cast<HBITMAP>(SelectObject(memDC, hbmp));

    // Fill background with dark fluent canvas
    HBRUSH bgBrush = CreateSolidBrush(RGB(28, 28, 30));
    FillRect(hdc, &rc, bgBrush);
    DeleteObject(bgBrush);

    // Aspect-fit thumbnail in target rectangle
    float scaleX = static_cast<float>(width) / bm.bmWidth;
    float scaleY = static_cast<float>(height) / bm.bmHeight;
    float scale = (scaleX < scaleY) ? scaleX : scaleY;
    if (scale > 3.0f) scale = 3.0f; // Limit excessive magnification

    int drawW = static_cast<int>(bm.bmWidth * scale);
    int drawH = static_cast<int>(bm.bmHeight * scale);
    int drawX = rc.left + (width - drawW) / 2;
    int drawY = rc.top + (height - drawH) / 2;

    SetStretchBltMode(hdc, HALFTONE);
    SetBrushOrgEx(hdc, 0, 0, nullptr);

    BLENDFUNCTION bf = {};
    bf.BlendOp = AC_SRC_OVER;
    bf.BlendFlags = 0;
    bf.SourceConstantAlpha = 255;
    bf.AlphaFormat = AC_SRC_ALPHA;

    AlphaBlend(hdc, drawX, drawY, drawW, drawH, memDC, 0, 0, bm.bmWidth, bm.bmHeight, bf);

    SelectObject(memDC, oldBmp);
    DeleteDC(memDC);
    ReleaseDC(hwnd, hdc);
    DeleteObject(hbmp);

    return S_OK;
}

} // namespace ShellThumbs
