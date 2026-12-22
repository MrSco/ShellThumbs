// SPDX-License-Identifier: MIT
// XcfRender.cpp: ShellThumbs thumbnail and preview renderer for xcf formats.
#include "XcfRender.h"
#include "../../common/ZipExtractor.h"
#include <vector>
#include <algorithm>

namespace {

inline uint32_t ReadBe32(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

inline int32_t ReadBe32Signed(const uint8_t* p) {
    return (int32_t)ReadBe32(p);
}

bool DecodeRleChannel(const uint8_t* data, size_t size, size_t& offset, size_t count, std::vector<uint8_t>& out) {
    out.clear();
    out.reserve(count);

    while (out.size() < count && offset < size) {
        uint8_t b = data[offset++];
        if (b <= 126) {
            size_t run = (size_t)b + 1;
            if (offset >= size) break;
            uint8_t val = data[offset++];
            out.insert(out.end(), run, val);
        } else if (b == 127) {
            if (offset + 3 > size) break;
            size_t run = ((size_t)data[offset] << 8) | data[offset + 1];
            offset += 2;
            uint8_t val = data[offset++];
            out.insert(out.end(), run, val);
        } else if (b == 128) {
            if (offset + 2 > size) break;
            size_t run = ((size_t)data[offset] << 8) | data[offset + 1];
            offset += 2;
            if (offset + run > size) run = size - offset;
            out.insert(out.end(), data + offset, data + offset + run);
            offset += run;
        } else { // 129..255
            size_t run = 256 - (size_t)b;
            if (offset + run > size) run = size - offset;
            out.insert(out.end(), data + offset, data + offset + run);
            offset += run;
        }
    }

    if (out.size() > count) {
        out.resize(count);
    }
    return out.size() == count;
}

HRESULT DecodeXcfToBitmapInternal(const uint8_t* data, size_t size, UINT reqW, UINT reqH, HBITMAP* outBitmap) {
    if (!data || size < 26 || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;

    // Check magic: "gimp xcf "
    if (memcmp(data, "gimp xcf ", 9) != 0) return E_FAIL;

    uint32_t canvasW = ReadBe32(data + 14);
    uint32_t canvasH = ReadBe32(data + 18);
    // uint32_t baseType = ReadBe32(data + 22);

    if (canvasW == 0 || canvasH == 0 || canvasW > 32768 || canvasH > 32768) return E_FAIL;
    if ((uint64_t)canvasW * canvasH > 200'000'000) return E_FAIL;

    // Skip image properties
    size_t cur = 26;
    while (cur + 8 <= size) {
        uint32_t propType = ReadBe32(data + cur);
        uint32_t propLen = ReadBe32(data + cur + 4);
        cur += 8 + (size_t)propLen;
        if (propType == 0) break; // PROP_END
    }

    // Read layer offsets until 0
    std::vector<uint32_t> layerOffsets;
    while (cur + 4 <= size) {
        uint32_t off = ReadBe32(data + cur);
        cur += 4;
        if (off == 0) break;
        layerOffsets.push_back(off);
    }

    if (layerOffsets.empty()) return E_FAIL;

    // Allocate canvas (BGRA) initialized to solid white (0xFFFFFFFF)
    // GIMP documents with transparent background layers (e.g. diagrams/lineart)
    // composite onto white so black lines/text remain sharp and visible.
    std::vector<uint32_t> canvas(canvasW * canvasH, 0xFFFFFFFF);

    uint64_t layerPixels = 0; // all layers together: many can point at the same data

    // Composite layers bottom to top (layerOffsets are ordered top-to-bottom)
    for (int lIdx = (int)layerOffsets.size() - 1; lIdx >= 0; --lIdx) {
        size_t off = layerOffsets[lIdx];
        if (off + 16 > size) continue;

        uint32_t lw = ReadBe32(data + off);
        uint32_t lh = ReadBe32(data + off + 4);
        uint32_t ltype = ReadBe32(data + off + 8);
        uint32_t nameLen = ReadBe32(data + off + 12);
        size_t lCur = off + 16 + nameLen;

        bool visible = true;
        int32_t ox = 0, oy = 0;

        // Read layer properties
        while (lCur + 8 <= size) {
            uint32_t pType = ReadBe32(data + lCur);
            uint32_t pLen = ReadBe32(data + lCur + 4);
            const uint8_t* pPayload = data + lCur + 8;
            if (lCur + 8 + (size_t)pLen > size) break;
            lCur += 8 + (size_t)pLen;
            if (pType == 0) break;         // PROP_END
            if (pType == 6 && pLen >= 4) { // PROP_VISIBLE
                visible = (ReadBe32(pPayload) != 0);
            } else if (pType == 15 && pLen >= 8) { // PROP_OFFSETS
                ox = ReadBe32Signed(pPayload);
                oy = ReadBe32Signed(pPayload + 4);
            }
        }

        if (!visible || lw == 0 || lh == 0 || lCur + 8 > size) continue;

        uint32_t hierOff = ReadBe32(data + lCur);
        if ((uint64_t)hierOff + 16 > size) continue;

        uint32_t bpp = ReadBe32(data + hierOff + 8);
        uint32_t level0Off = ReadBe32(data + hierOff + 12);
        if ((uint64_t)level0Off + 8 > size || bpp == 0 || bpp > 4) continue;

        // Read tile offsets from level 0
        size_t tp = (size_t)level0Off + 8;
        std::vector<uint32_t> tiles;
        while (tp + 4 <= size) {
            uint32_t toff = ReadBe32(data + tp);
            tp += 4;
            if (toff == 0) break;
            tiles.push_back(toff);
        }

        if (lw > 262144 || lh > 262144 || (uint64_t)lw * lh > 200'000'000) continue;
        layerPixels += (uint64_t)lw * lh;
        if (layerPixels > 1'000'000'000) break;
        uint32_t cols = (lw + 63) / 64;
        uint32_t rows = (lh + 63) / 64;
        if (tiles.size() < (size_t)(cols * rows)) continue;

        std::vector<uint32_t> layerBits(lw * lh, 0);

        for (uint32_t tIdx = 0; tIdx < cols * rows; ++tIdx) {
            uint32_t row = tIdx / cols;
            uint32_t col = tIdx % cols;
            uint32_t tw = (std::min)(64U, lw - col * 64);
            uint32_t th = (std::min)(64U, lh - row * 64);
            size_t pixelCount = (size_t)tw * th;

            size_t tileOff = tiles[tIdx];
            if (tileOff >= size) continue;

            std::vector<std::vector<uint8_t>> channels(bpp);
            bool tileOk = true;
            for (uint32_t c = 0; c < bpp; ++c) {
                if (!DecodeRleChannel(data, size, tileOff, pixelCount, channels[c])) {
                    tileOk = false;
                    break;
                }
            }
            if (!tileOk) continue;

            for (uint32_t ty = 0; ty < th; ++ty) {
                uint32_t layerY = row * 64 + ty;
                if (layerY >= lh) break;
                uint32_t* pLayerRow = &layerBits[layerY * lw + (col * 64)];

                for (uint32_t tx = 0; tx < tw; ++tx) {
                    size_t pIdx = ty * tw + tx;
                    uint8_t r = 0, g = 0, b = 0, a = 255;
                    if (ltype == 0 || ltype == 1) { // RGB or RGBA
                        r = channels[0][pIdx];
                        g = (bpp >= 2) ? channels[1][pIdx] : r;
                        b = (bpp >= 3) ? channels[2][pIdx] : r;
                        a = (bpp >= 4) ? channels[3][pIdx] : 255;
                    } else { // Gray or Indexed
                        uint8_t v = channels[0][pIdx];
                        r = g = b = v;
                        a = (bpp >= 2) ? channels[1][pIdx] : 255;
                    }
                    // BGRA format
                    pLayerRow[tx] = ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
                }
            }
        }

        // Alpha-blend layer into canvas at (ox, oy)
        for (uint32_t ly = 0; ly < lh; ++ly) {
            int cy = (int)ly + oy;
            if (cy < 0 || cy >= (int)canvasH) continue;

            const uint32_t* pSrcRow = &layerBits[ly * lw];
            uint32_t* pDstRow = &canvas[cy * canvasW];

            for (uint32_t lx = 0; lx < lw; ++lx) {
                int cx = (int)lx + ox;
                if (cx < 0 || cx >= (int)canvasW) continue;

                uint32_t srcPix = pSrcRow[lx];
                uint32_t sa = (srcPix >> 24) & 0xFF;
                if (sa == 0) continue;

                if (sa == 255) {
                    pDstRow[cx] = srcPix;
                } else {
                    uint32_t dstPix = pDstRow[cx];
                    uint32_t da = (dstPix >> 24) & 0xFF;

                    uint32_t sr = (srcPix >> 16) & 0xFF;
                    uint32_t sg = (srcPix >> 8) & 0xFF;
                    uint32_t sb = srcPix & 0xFF;

                    uint32_t dr = (dstPix >> 16) & 0xFF;
                    uint32_t dg = (dstPix >> 8) & 0xFF;
                    uint32_t db = dstPix & 0xFF;

                    uint32_t outA = sa + (da * (255 - sa)) / 255;
                    if (outA > 0) {
                        uint32_t outR = (sr * sa + dr * da * (255 - sa) / 255) / outA;
                        uint32_t outG = (sg * sa + dg * da * (255 - sa) / 255) / outA;
                        uint32_t outB = (sb * sa + db * da * (255 - sa) / 255) / outA;
                        pDstRow[cx] = (outA << 24) | (outR << 16) | (outG << 8) | outB;
                    }
                }
            }
        }
    }

    // Create 32bpp BGRA DIB section
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = (LONG)canvasW;
    bi.bmiHeader.biHeight = -(LONG)canvasH;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HDC screenDC = GetDC(nullptr);
    HBITMAP hBmp = CreateDIBSection(screenDC, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screenDC);
    if (!hBmp || !bits) return E_FAIL;

    memcpy(bits, canvas.data(), canvas.size() * sizeof(uint32_t));
    if (bits) {
        uint32_t* p = (uint32_t*)bits;
        for (size_t i = 0; i < canvas.size(); ++i) {
            p[i] |= 0xFF000000;
        }
    }

    // Downscale if requested
    if (reqW > 0 && reqH > 0 && (canvasW > reqW || canvasH > reqH)) {
        float scale = (std::min)((float)reqW / canvasW, (float)reqH / canvasH);
        UINT targetW = (std::max)(1U, (UINT)(canvasW * scale));
        UINT targetH = (std::max)(1U, (UINT)(canvasH * scale));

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
            StretchBlt(memDC2, 0, 0, targetW, targetH, memDC1, 0, 0, canvasW, canvasH, SRCCOPY);
            SelectObject(memDC2, old2);
            DeleteDC(memDC2);
            SelectObject(memDC1, old1);
            DeleteDC(memDC1);
            DeleteObject(hBmp);
            if (scaledBits) {
                uint32_t* p = (uint32_t*)scaledBits;
                for (size_t i = 0; i < (size_t)targetW * targetH; ++i) {
                    p[i] |= 0xFF000000;
                }
            }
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

HRESULT RenderXcfStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!stream || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;
    std::vector<uint8_t> buf;
    if (!ShellThumbs::ReadSourceBytes(nullptr, stream, buf)) return E_FAIL;
    return DecodeXcfToBitmapInternal(buf.data(), buf.size(), width, height, outBitmap);
}

HRESULT RenderXcfToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!filePath || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;
    std::vector<uint8_t> buf;
    if (!ShellThumbs::ReadSourceBytes(filePath, nullptr, buf)) return E_FAIL;
    return DecodeXcfToBitmapInternal(buf.data(), buf.size(), width, height, outBitmap);
}

HRESULT RenderXcfStreamToWindow(IStream* stream, HWND hwnd) {
    if (!stream || !IsWindow(hwnd)) return E_INVALIDARG;
    RECT rc{};
    GetClientRect(hwnd, &rc);
    int width = rc.right - rc.left;
    int height = rc.bottom - rc.top;
    if (width <= 0 || height <= 0) return S_OK;

    HBITMAP bitmap = nullptr;
    HRESULT hr = RenderXcfStreamToBitmap(stream, (UINT)width, (UINT)height, &bitmap);
    if (FAILED(hr) || !bitmap) return hr;

    hr = ShellThumbs::RenderBitmapToWindow(bitmap, hwnd);
    DeleteObject(bitmap);
    return hr;
}

HRESULT RenderXcfToWindow(const wchar_t* filePath, HWND hwnd) {
    if (!filePath || !IsWindow(hwnd)) return E_INVALIDARG;
    Microsoft::WRL::ComPtr<IStream> stream;
    HRESULT hr = SHCreateStreamOnFileEx(filePath, STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL, FALSE,
                                        nullptr, &stream);
    if (FAILED(hr)) return hr;
    return RenderXcfStreamToWindow(stream.Get(), hwnd);
}
