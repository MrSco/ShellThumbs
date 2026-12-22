// SPDX-License-Identifier: MIT
// PcxRender.cpp: ShellThumbs thumbnail and preview renderer for pcx formats.
#include "PcxRender.h"
#include "../../common/ZipExtractor.h"

#pragma pack(push, 1)
struct PcxHeader {
    uint8_t manufacturer; // 10
    uint8_t version;      // 5
    uint8_t encoding;     // 1 = RLE
    uint8_t bitsPerPixel; // 1, 4, 8
    uint16_t xMin, yMin, xMax, yMax;
    uint16_t hDpi, vDpi;
    uint8_t colormap[48]; // 16-color palette
    uint8_t reserved;
    uint8_t numPlanes; // 1, 3, 4
    uint16_t bytesPerLine;
    uint16_t paletteInfo;
    uint16_t hScreenSize, vScreenSize;
    uint8_t filler[54];
};
#pragma pack(pop)

namespace {

HRESULT DecodePcxToBitmapInternal(const uint8_t* data, size_t size, UINT reqW, UINT reqH, HBITMAP* outBitmap) {
    if (!data || size < 128 || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;

    const PcxHeader* hdr = (const PcxHeader*)data;
    if (hdr->manufacturer != 10) return E_FAIL;
    if (hdr->xMax < hdr->xMin || hdr->yMax < hdr->yMin) return E_FAIL;

    uint32_t width = (uint32_t)(hdr->xMax - hdr->xMin + 1);
    uint32_t height = (uint32_t)(hdr->yMax - hdr->yMin + 1);
    if (width == 0 || height == 0 || width > 32768 || height > 32768) return E_FAIL;
    if ((uint64_t)width * height > 200'000'000) return E_FAIL;

    uint32_t bytesPerLine = hdr->bytesPerLine;
    uint32_t numPlanes = hdr->numPlanes;
    uint32_t scanlineBytes = bytesPerLine * numPlanes;
    if (scanlineBytes == 0 || scanlineBytes > 65536) return E_FAIL;

    // Create 32bpp BGRA DIB section
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = (LONG)width;
    bi.bmiHeader.biHeight = -(LONG)height; // top-down
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HDC screenDC = GetDC(nullptr);
    HBITMAP hBmp = CreateDIBSection(screenDC, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screenDC);
    if (!hBmp || !bits) return E_FAIL;

    uint32_t* pDest = (uint32_t*)bits;

    // Check 256-color VGA palette at end of file (last 769 bytes: 0x0C followed by 768 bytes RGB)
    const uint8_t* vgaPalette = nullptr;
    if (hdr->bitsPerPixel == 8 && numPlanes == 1 && size >= 769) {
        if (data[size - 769] == 0x0C) {
            vgaPalette = &data[size - 768];
        }
    }

    // Decode scanlines
    // The picture may be wider than its lines have data for: room for that, left black.
    std::vector<uint8_t> scanline(scanlineBytes + width + 1, 0);
    size_t offset = 128; // Data starts after header

    for (uint32_t y = 0; y < height; ++y) {
        size_t linePos = 0;
        while (linePos < scanlineBytes && offset < size) {
            uint8_t byte = data[offset++];
            if ((byte & 0xC0) == 0xC0) {
                uint8_t count = byte & 0x3F;
                if (offset >= size) break;
                uint8_t val = data[offset++];
                while (count-- > 0 && linePos < scanlineBytes) {
                    scanline[linePos++] = val;
                }
            } else {
                scanline[linePos++] = byte;
            }
        }

        uint32_t* rowOut = pDest + (y * width);

        if (numPlanes == 3 && hdr->bitsPerPixel == 8) {
            // 24-bit TrueColor: plane 0 = R, plane 1 = G, plane 2 = B
            const uint8_t* rPlane = scanline.data();
            const uint8_t* gPlane = scanline.data() + bytesPerLine;
            const uint8_t* bPlane = scanline.data() + (bytesPerLine * 2);
            for (uint32_t x = 0; x < width; ++x) {
                uint8_t r = rPlane[x];
                uint8_t g = gPlane[x];
                uint8_t b = bPlane[x];
                rowOut[x] = 0xFF000000 | (r << 16) | (g << 8) | b;
            }
        } else if (numPlanes == 1 && hdr->bitsPerPixel == 8) {
            // 8-bit paletted
            for (uint32_t x = 0; x < width; ++x) {
                uint8_t idx = scanline[x];
                if (vgaPalette) {
                    uint8_t r = vgaPalette[idx * 3];
                    uint8_t g = vgaPalette[idx * 3 + 1];
                    uint8_t b = vgaPalette[idx * 3 + 2];
                    rowOut[x] = 0xFF000000 | (r << 16) | (g << 8) | b;
                } else {
                    rowOut[x] = 0xFF000000 | (idx << 16) | (idx << 8) | idx;
                }
            }
        } else if (numPlanes == 4 && hdr->bitsPerPixel == 1) {
            // 16-color EGA (4 planes of 1 bit)
            for (uint32_t x = 0; x < width; ++x) {
                int byteIdx = x >> 3;
                int bit = 7 - (x & 7);
                uint8_t cIdx = 0;
                for (uint32_t p = 0; p < 4; ++p) {
                    if (scanline[p * bytesPerLine + byteIdx] & (1 << bit)) {
                        cIdx |= (1 << p);
                    }
                }
                uint8_t r = hdr->colormap[cIdx * 3];
                uint8_t g = hdr->colormap[cIdx * 3 + 1];
                uint8_t b = hdr->colormap[cIdx * 3 + 2];
                rowOut[x] = 0xFF000000 | (r << 16) | (g << 8) | b;
            }
        } else {
            // 1-bit monochrome fallback
            for (uint32_t x = 0; x < width; ++x) {
                int byteIdx = x >> 3;
                int bit = 7 - (x & 7);
                bool isSet = (scanline[byteIdx] & (1 << bit)) != 0;
                rowOut[x] = isSet ? 0xFFFFFFFF : 0xFF000000;
            }
        }
    }

    // Downscale if edge requested and smaller than original
    if (reqW > 0 && reqH > 0 && (width > reqW || height > reqH)) {
        float scale = (std::min)((float)reqW / width, (float)reqH / height);
        UINT targetW = (std::max)(1U, (UINT)(width * scale));
        UINT targetH = (std::max)(1U, (UINT)(height * scale));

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
            StretchBlt(memDC2, 0, 0, targetW, targetH, memDC1, 0, 0, width, height, SRCCOPY);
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

HRESULT RenderPcxStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!stream || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;
    std::vector<uint8_t> buf;
    if (!ShellThumbs::ReadSourceBytes(nullptr, stream, buf)) return E_FAIL;
    return DecodePcxToBitmapInternal(buf.data(), buf.size(), width, height, outBitmap);
}

HRESULT RenderPcxToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!filePath || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;
    std::vector<uint8_t> buf;
    if (!ShellThumbs::ReadSourceBytes(filePath, nullptr, buf)) return E_FAIL;
    return DecodePcxToBitmapInternal(buf.data(), buf.size(), width, height, outBitmap);
}

HRESULT RenderPcxStreamToWindow(IStream* stream, HWND hwnd) {
    if (!stream || !IsWindow(hwnd)) return E_INVALIDARG;
    RECT rc{};
    GetClientRect(hwnd, &rc);
    int width = rc.right - rc.left;
    int height = rc.bottom - rc.top;
    if (width <= 0 || height <= 0) return S_OK;

    HBITMAP bitmap = nullptr;
    HRESULT hr = RenderPcxStreamToBitmap(stream, (UINT)width, (UINT)height, &bitmap);
    if (FAILED(hr) || !bitmap) return hr;

    hr = ShellThumbs::RenderBitmapToWindow(bitmap, hwnd);
    DeleteObject(bitmap);
    return hr;
}

HRESULT RenderPcxToWindow(const wchar_t* filePath, HWND hwnd) {
    if (!filePath || !IsWindow(hwnd)) return E_INVALIDARG;
    Microsoft::WRL::ComPtr<IStream> stream;
    HRESULT hr = SHCreateStreamOnFileEx(filePath, STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL, FALSE,
                                        nullptr, &stream);
    if (FAILED(hr)) return hr;
    return RenderPcxStreamToWindow(stream.Get(), hwnd);
}
