// SPDX-License-Identifier: MIT
// WbmpRender.cpp: ShellThumbs thumbnail and preview renderer for wbmp formats.
#include "WbmpRender.h"
#include "../../common/ZipExtractor.h"

namespace {

bool DecodeMultiByte(const uint8_t* data, size_t size, size_t& offset, uint32_t& value) {
    value = 0;
    while (offset < size) {
        uint8_t b = data[offset++];
        value = (value << 7) | (b & 0x7F);
        if ((b & 0x80) == 0) return true;
    }
    return false;
}

HRESULT DecodeWbmpToBitmapInternal(const uint8_t* data, size_t size, UINT reqW, UINT reqH, HBITMAP* outBitmap) {
    if (!data || size < 6 || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;

    size_t offset = 0;
    uint32_t wbType = 0;
    if (!DecodeMultiByte(data, size, offset, wbType)) return E_FAIL;
    if (wbType != 0) return E_FAIL; // Type 0 is standard B/W

    if (offset >= size) return E_FAIL;
    uint8_t fixHeader = data[offset++];
    if (fixHeader != 0) return E_FAIL;

    uint32_t origW = 0, origH = 0;
    if (!DecodeMultiByte(data, size, offset, origW)) return E_FAIL;
    if (!DecodeMultiByte(data, size, offset, origH)) return E_FAIL;
    if (origW == 0 || origH == 0 || origW > 32768 || origH > 32768) return E_FAIL;

    size_t rowStride = (origW + 7) / 8;
    size_t neededData = rowStride * origH;
    if (offset + neededData > size) return E_FAIL;

    const uint8_t* pixelSrc = &data[offset];

    // Create 32bpp BGRA DIB section
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = (LONG)origW;
    bi.bmiHeader.biHeight = -(LONG)origH; // top-down
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HDC screenDC = GetDC(nullptr);
    HBITMAP hBmp = CreateDIBSection(screenDC, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screenDC);
    if (!hBmp || !bits) return E_FAIL;

    uint32_t* pDest = (uint32_t*)bits;
    for (uint32_t y = 0; y < origH; ++y) {
        const uint8_t* pRow = pixelSrc + (y * rowStride);
        for (uint32_t x = 0; x < origW; ++x) {
            uint8_t byteVal = pRow[x >> 3];
            int bit = 7 - (x & 7);
            bool isWhite = (byteVal & (1 << bit)) != 0;
            // In WBMP: 1 is White, 0 is Black
            pDest[y * origW + x] = isWhite ? 0xFFFFFFFF : 0xFF000000;
        }
    }

    // Downscale if edge requested and smaller than original
    if (reqW > 0 && reqH > 0 && (origW > reqW || origH > reqH)) {
        float scale = (std::min)((float)reqW / origW, (float)reqH / origH);
        UINT targetW = (std::max)(1U, (UINT)(origW * scale));
        UINT targetH = (std::max)(1U, (UINT)(origH * scale));

        HDC memDC1 = CreateCompatibleDC(nullptr);
        HDC memDC2 = CreateCompatibleDC(nullptr);
        HGDIOBJ old1 = SelectObject(memDC1, hBmp);

        BITMAPINFO biScaled{};
        biScaled.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        biScaled.bmiHeader.biWidth = (LONG)targetW;
        biScaled.bmiHeader.biHeight = -(LONG)targetH;
        biScaled.bmiHeader.biPlanes = 1;
        biScaled.bmiHeader.biBitCount = 32;
        biScaled.bmiHeader.biCompression = BI_RGB;

        void* scaledBits = nullptr;
        HDC screenDC2 = GetDC(nullptr);
        HBITMAP hScaled = CreateDIBSection(screenDC2, &biScaled, DIB_RGB_COLORS, &scaledBits, nullptr, 0);
        ReleaseDC(nullptr, screenDC2);

        if (hScaled) {
            HGDIOBJ old2 = SelectObject(memDC2, hScaled);
            SetStretchBltMode(memDC2, HALFTONE);
            StretchBlt(memDC2, 0, 0, targetW, targetH, memDC1, 0, 0, origW, origH, SRCCOPY);
            SelectObject(memDC2, old2);
            DeleteDC(memDC2);
            SelectObject(memDC1, old1);
            DeleteDC(memDC1);
            DeleteObject(hBmp);
            *outBitmap = hScaled;
            return S_OK;
        }
        DeleteDC(memDC2);
        SelectObject(memDC1, old1);
        DeleteDC(memDC1);
    }

    *outBitmap = hBmp;
    return S_OK;
}

} // namespace

HRESULT RenderWbmpStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!stream || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;
    std::vector<uint8_t> buf;
    if (!ShellThumbs::ReadSourceBytes(nullptr, stream, buf)) return E_FAIL;
    return DecodeWbmpToBitmapInternal(buf.data(), buf.size(), width, height, outBitmap);
}

HRESULT RenderWbmpToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!filePath || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;
    std::vector<uint8_t> buf;
    if (!ShellThumbs::ReadSourceBytes(filePath, nullptr, buf)) return E_FAIL;
    return DecodeWbmpToBitmapInternal(buf.data(), buf.size(), width, height, outBitmap);
}

HRESULT RenderWbmpStreamToWindow(IStream* stream, HWND hwnd) {
    if (!stream || !IsWindow(hwnd)) return E_INVALIDARG;
    RECT rc{};
    GetClientRect(hwnd, &rc);
    int width = rc.right - rc.left;
    int height = rc.bottom - rc.top;
    if (width <= 0 || height <= 0) return S_OK;

    HBITMAP bitmap = nullptr;
    HRESULT hr = RenderWbmpStreamToBitmap(stream, (UINT)width, (UINT)height, &bitmap);
    if (FAILED(hr) || !bitmap) return hr;

    hr = ShellThumbs::RenderBitmapToWindow(bitmap, hwnd);
    DeleteObject(bitmap);
    return hr;
}

HRESULT RenderWbmpToWindow(const wchar_t* filePath, HWND hwnd) {
    if (!filePath || !IsWindow(hwnd)) return E_INVALIDARG;
    Microsoft::WRL::ComPtr<IStream> stream;
    HRESULT hr = SHCreateStreamOnFileEx(filePath, STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL, FALSE,
                                        nullptr, &stream);
    if (FAILED(hr)) return hr;
    return RenderWbmpStreamToWindow(stream.Get(), hwnd);
}
