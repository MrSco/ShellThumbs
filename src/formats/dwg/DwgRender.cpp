// SPDX-License-Identifier: MIT
// DwgRender.cpp: ShellThumbs thumbnail and preview renderer for dwg formats.
#include "DwgRender.h"
#include <wincodec.h>
#include <shlwapi.h>
#include <wrl/client.h>
#include <vector>
#include <algorithm>
#include <cmath>

#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "msimg32.lib")

using Microsoft::WRL::ComPtr;

namespace {

HRESULT DecodeWicImage(const uint8_t* data, size_t size, UINT reqWidth, UINT reqHeight, HBITMAP* outBitmap) {
    if (!data || !size || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;

    std::vector<uint8_t> wrappedBmp;
    if (size >= sizeof(BITMAPINFOHEADER) && *(const uint32_t*)data == sizeof(BITMAPINFOHEADER)) {
        const BITMAPINFOHEADER* bih = (const BITMAPINFOHEADER*)data;
        if (bih->biWidth > 0 && bih->biHeight != 0 && bih->biPlanes == 1 &&
            (bih->biBitCount == 1 || bih->biBitCount == 4 || bih->biBitCount == 8 || bih->biBitCount == 16 ||
             bih->biBitCount == 24 || bih->biBitCount == 32)) {
            uint32_t numColors = bih->biClrUsed;
            if (numColors == 0 && bih->biBitCount <= 8) {
                numColors = 1U << bih->biBitCount;
            }
            uint32_t offBits =
                (uint32_t)(sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER) + numColors * sizeof(RGBQUAD));
            BITMAPFILEHEADER bfh{};
            bfh.bfType = 0x4D42; // 'BM'
            bfh.bfSize = (DWORD)(sizeof(BITMAPFILEHEADER) + size);
            bfh.bfOffBits = offBits;

            wrappedBmp.resize(sizeof(BITMAPFILEHEADER) + size);
            memcpy(wrappedBmp.data(), &bfh, sizeof(BITMAPFILEHEADER));
            memcpy(wrappedBmp.data() + sizeof(BITMAPFILEHEADER), data, size);

            data = wrappedBmp.data();
            size = wrappedBmp.size();
        }
    }

    ComPtr<IWICImagingFactory> factory;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
    if (FAILED(hr)) return hr;

    ComPtr<IWICStream> wicStream;
    hr = factory->CreateStream(&wicStream);
    if (FAILED(hr)) return hr;

    hr = wicStream->InitializeFromMemory((BYTE*)data, (DWORD)size);
    if (FAILED(hr)) return hr;

    ComPtr<IWICBitmapDecoder> decoder;
    hr = factory->CreateDecoderFromStream(wicStream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder);
    if (FAILED(hr)) return hr;

    ComPtr<IWICBitmapFrameDecode> frame;
    hr = decoder->GetFrame(0, &frame);
    if (FAILED(hr)) return hr;

    UINT origW = 0, origH = 0;
    frame->GetSize(&origW, &origH);
    if (!origW || !origH) return E_FAIL;

    ComPtr<IWICBitmapSource> source = frame;

    if (reqWidth > 0 && reqHeight > 0 && (origW > reqWidth || origH > reqHeight)) {
        float scale = (std::min)((float)reqWidth / origW, (float)reqHeight / origH);
        UINT targetW = (std::max)(1U, (UINT)(origW * scale));
        UINT targetH = (std::max)(1U, (UINT)(origH * scale));

        ComPtr<IWICBitmapScaler> scaler;
        if (SUCCEEDED(factory->CreateBitmapScaler(&scaler))) {
            if (SUCCEEDED(scaler->Initialize(source.Get(), targetW, targetH, WICBitmapInterpolationModeFant))) {
                source = scaler;
            }
        }
    }

    ComPtr<IWICFormatConverter> converter;
    hr = factory->CreateFormatConverter(&converter);
    if (FAILED(hr)) return hr;

    hr = converter->Initialize(source.Get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0.0,
                               WICBitmapPaletteTypeCustom);
    if (FAILED(hr)) return hr;

    UINT finalW = 0, finalH = 0;
    converter->GetSize(&finalW, &finalH);

    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = (LONG)finalW;
    bi.bmiHeader.biHeight = -(LONG)finalH;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HDC screenDC = GetDC(nullptr);
    HBITMAP hBmp = CreateDIBSection(screenDC, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screenDC);

    if (hBmp && bits) {
        UINT stride = finalW * 4;
        UINT bufferSize = stride * finalH;
        hr = converter->CopyPixels(nullptr, stride, bufferSize, (BYTE*)bits);
        if (SUCCEEDED(hr)) {
            uint32_t* px = (uint32_t*)bits;
            uint32_t c00 = px[0];
            uint32_t c10 = px[finalW - 1];
            uint32_t c01 = px[(finalH - 1) * finalW];
            uint32_t c11 = px[(finalH - 1) * finalW + finalW - 1];

            auto getR = [](uint32_t c) { return (int)((c >> 16) & 0xFF); };
            auto getG = [](uint32_t c) { return (int)((c >> 8) & 0xFF); };
            auto getB = [](uint32_t c) { return (int)(c & 0xFF); };

            int bgR = getR(c00);
            int bgG = getG(c00);
            int bgB = getB(c00);

            auto colorDist = [](int r1, int g1, int b1, int r2, int g2, int b2) {
                int dr = r1 - r2, dg = g1 - g2, db = b1 - b2;
                return (int)std::sqrt((float)(dr * dr + dg * dg + db * db));
            };

            bool uniformBg = (colorDist(bgR, bgG, bgB, getR(c10), getG(c10), getB(c10)) < 25) &&
                             (colorDist(bgR, bgG, bgB, getR(c01), getG(c01), getB(c01)) < 25) &&
                             (colorDist(bgR, bgG, bgB, getR(c11), getG(c11), getB(c11)) < 25);

            const uint32_t kCadDarkBg = 0xFF1A1D20; // Opaque CAD dark background RGB(26, 29, 32)
            int bgLum = (bgR * 299 + bgG * 587 + bgB * 114) / 1000;
            bool isLightBg = (bgLum >= 100);

            if (uniformBg) {
                int minX = (int)finalW, maxX = -1, minY = (int)finalH, maxY = -1;
                for (int y = 0; y < (int)finalH; ++y) {
                    for (int x = 0; x < (int)finalW; ++x) {
                        uint32_t c = px[y * finalW + x];
                        int d = colorDist(bgR, bgG, bgB, getR(c), getG(c), getB(c));
                        if (d >= 20) {
                            if (x < minX) minX = x;
                            if (x > maxX) maxX = x;
                            if (y < minY) minY = y;
                            if (y > maxY) maxY = y;
                        }
                    }
                }

                if (minX <= maxX && minY <= maxY) {
                    int contentW = maxX - minX + 1;
                    int contentH = maxY - minY + 1;

                    UINT targetW = (reqWidth > 0) ? reqWidth : 256;
                    UINT targetH = (reqHeight > 0) ? reqHeight : 256;

                    BITMAPINFO biTarget{};
                    biTarget.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                    biTarget.bmiHeader.biWidth = (LONG)targetW;
                    biTarget.bmiHeader.biHeight = -(LONG)targetH;
                    biTarget.bmiHeader.biPlanes = 1;
                    biTarget.bmiHeader.biBitCount = 32;
                    biTarget.bmiHeader.biCompression = BI_RGB;

                    void* targetBits = nullptr;
                    HDC targetDC = GetDC(nullptr);
                    HBITMAP hTargetBmp = CreateDIBSection(targetDC, &biTarget, DIB_RGB_COLORS, &targetBits, nullptr, 0);
                    ReleaseDC(nullptr, targetDC);

                    if (hTargetBmp && targetBits) {
                        uint32_t* tpx = (uint32_t*)targetBits;
                        // Fill canvas with opaque dark background so Explorer dark/light mode renders seamlessly
                        for (size_t i = 0; i < (size_t)targetW * targetH; ++i) {
                            tpx[i] = kCadDarkBg;
                        }

                        float padRatio = 0.88f;
                        float availW = targetW * padRatio;
                        float availH = targetH * padRatio;
                        float scale = (std::min)(availW / contentW, availH / contentH);

                        int destW = (std::max)(1, (int)(contentW * scale));
                        int destH = (std::max)(1, (int)(contentH * scale));
                        int destX = ((int)targetW - destW) / 2;
                        int destY = ((int)targetH - destH) / 2;

                        for (int dy = 0; dy < destH; ++dy) {
                            int sy = minY + (int)(dy / scale);
                            if (sy > maxY) sy = maxY;
                            for (int dx = 0; dx < destW; ++dx) {
                                int sx = minX + (int)(dx / scale);
                                if (sx > maxX) sx = maxX;

                                uint32_t c = px[sy * finalW + sx];
                                int d = colorDist(bgR, bgG, bgB, getR(c), getG(c), getB(c));
                                int tx = destX + dx;
                                int ty = destY + dy;
                                if (tx >= 0 && tx < (int)targetW && ty >= 0 && ty < (int)targetH) {
                                    if (d >= 20) {
                                        int r = getR(c);
                                        int g = getG(c);
                                        int b = getB(c);
                                        int lum = (r * 299 + g * 587 + b * 114) / 1000;
                                        int maxC = (std::max)({r, g, b});
                                        int minC = (std::min)({r, g, b});
                                        int sat = maxC - minC;

                                        uint32_t outColor;
                                        if (isLightBg && sat <= 35 &&
                                            (lum < 130 || (bgLum > lum && (bgLum - lum) > 35))) {
                                            // Black/dark vector line on light/gray background -> crisp pure white
                                            outColor = 0xFFFFFFFF;
                                        } else if (isLightBg && sat <= 35 && lum >= 130 && lum < 220) {
                                            // Smooth anti-aliased edge between white vector and dark background
                                            float t = 1.0f - (float)(std::min)(255, lum) / 255.0f;
                                            int outR = (int)(26 + t * (255 - 26));
                                            int outG = (int)(29 + t * (255 - 29));
                                            int outB = (int)(32 + t * (255 - 32));
                                            outColor = (0xFF << 24) | (outR << 16) | (outG << 8) | outB;
                                        } else if (sat > 35) {
                                            // Colored vector (e.g. AutoCAD layer colors)
                                            if (lum < 90) {
                                                float factor = 150.0f / (float)(std::max)(1, lum);
                                                int nr = (std::min)(255, (int)(r * factor));
                                                int ng = (std::min)(255, (int)(g * factor));
                                                int nb = (std::min)(255, (int)(b * factor));
                                                outColor = (0xFF << 24) | (nr << 16) | (ng << 8) | nb;
                                            } else {
                                                outColor = (c & 0x00FFFFFF) | 0xFF000000;
                                            }
                                        } else {
                                            outColor = 0xFFFFFFFF;
                                        }
                                        tpx[ty * targetW + tx] = outColor;
                                    }
                                }
                            }
                        }

                        DeleteObject(hBmp);
                        *outBitmap = hTargetBmp;
                        return S_OK;
                    }
                }
            }

            // Fallback for non-uniform background: ensure dark background and white vectors
            if (isLightBg) {
                for (size_t i = 0; i < (size_t)finalW * finalH; ++i) {
                    uint32_t c = px[i];
                    int r = getR(c), g = getG(c), b = getB(c);
                    int d = colorDist(bgR, bgG, bgB, r, g, b);
                    if (d < 25) {
                        px[i] = kCadDarkBg;
                    } else {
                        int lum = (r * 299 + g * 587 + b * 114) / 1000;
                        int maxC = (std::max)({r, g, b});
                        int minC = (std::min)({r, g, b});
                        if (maxC - minC <= 35 && (lum < 130 || (bgLum > lum && (bgLum - lum) > 35))) {
                            px[i] = 0xFFFFFFFF;
                        } else {
                            px[i] = (c & 0x00FFFFFF) | 0xFF000000;
                        }
                    }
                }
            } else {
                for (size_t i = 0; i < (size_t)finalW * finalH; ++i) {
                    px[i] |= 0xFF000000;
                }
            }

            *outBitmap = hBmp;
            return S_OK;
        }
        DeleteObject(hBmp);
    }
    return E_FAIL;
}

bool ExtractDwgPreview(const uint8_t* p, size_t size, UINT reqW, UINT reqH, HBITMAP* outBitmap) {
    if (!p || size < 32 || !outBitmap) return false;

    // Check AutoCAD signature: AC10xx
    if (p[0] != 'A' || p[1] != 'C' || p[2] != '1' || p[3] != '0') return false;

    // Method 1: Check header pointer at offset 0x0D
    uint32_t previewOffset = *(uint32_t*)&p[0x0D];
    if (previewOffset > 0 && (uint64_t)previewOffset + 24 <= size) {
        const uint8_t* rec = &p[previewOffset];
        // Check 16-byte ODA sentinel: 1F 25 6D 07 D4 36 28 28 9D 57 CA 3F 9D 44 10 2B
        static const uint8_t sentinel[16] = {0x1F, 0x25, 0x6D, 0x07, 0xD4, 0x36, 0x28, 0x28,
                                             0x9D, 0x57, 0xCA, 0x3F, 0x9D, 0x44, 0x10, 0x2B};
        if (memcmp(rec, sentinel, 16) == 0) {
            uint8_t imgCount = rec[20];
            size_t entryPos = (size_t)previewOffset + 21;
            for (uint8_t idx = 0; idx < imgCount && entryPos + 9 <= size; ++idx) {
                uint8_t typeCode = p[entryPos];
                (void)typeCode;
                uint32_t imgOffset = *(uint32_t*)&p[entryPos + 1];
                uint32_t imgLength = *(uint32_t*)&p[entryPos + 5];
                entryPos += 9;

                if ((uint64_t)imgOffset + imgLength <= size && imgLength > 16) {
                    // Try decoding the image (PNG or BMP)
                    if (SUCCEEDED(DecodeWicImage(&p[imgOffset], imgLength, reqW, reqH, outBitmap))) {
                        return true;
                    }
                }
            }
        }
    }

    // Method 2: Fast scan first 128KB for embedded PNG signature
    size_t scanLimit = (std::min)(size, (size_t)128 * 1024);
    for (size_t i = 16; i + 8 < scanLimit; ++i) {
        if (p[i] == 0x89 && p[i + 1] == 'P' && p[i + 2] == 'N' && p[i + 3] == 'G') {
            size_t maxLen = size - i;
            if (SUCCEEDED(DecodeWicImage(&p[i], maxLen, reqW, reqH, outBitmap))) {
                return true;
            }
        }
    }

    // Method 3: Scan for embedded BMP (BM header)
    for (size_t i = 16; i + 14 < scanLimit; ++i) {
        if (p[i] == 'B' && p[i + 1] == 'M') {
            uint32_t bmpSz = *(uint32_t*)&p[i + 2];
            if (bmpSz > 54 && i + bmpSz <= size) {
                if (SUCCEEDED(DecodeWicImage(&p[i], bmpSz, reqW, reqH, outBitmap))) {
                    return true;
                }
            }
        }
    }

    // Method 4: Scan for raw DIB (BITMAPINFOHEADER with valid dimensions)
    for (size_t i = 16; i + sizeof(BITMAPINFOHEADER) < scanLimit; ++i) {
        if (*(const uint32_t*)&p[i] == sizeof(BITMAPINFOHEADER)) {
            const BITMAPINFOHEADER* bih = (const BITMAPINFOHEADER*)&p[i];
            if (bih->biWidth > 16 && bih->biWidth < 4096 && bih->biHeight > 16 && bih->biHeight < 4096 &&
                bih->biPlanes == 1 && (bih->biBitCount == 8 || bih->biBitCount == 24 || bih->biBitCount == 32)) {
                size_t maxLen = size - i;
                if (SUCCEEDED(DecodeWicImage(&p[i], maxLen, reqW, reqH, outBitmap))) {
                    return true;
                }
            }
        }
    }

    return false;
}

bool ReadSourceBytes(LPCWSTR filePath, IStream* stream, std::vector<uint8_t>& outBuf) {
    if (stream) {
        STATSTG stat{};
        if (SUCCEEDED(stream->Stat(&stat, STATFLAG_NONAME)) && stat.cbSize.QuadPart > 0) {
            size_t total = (size_t)stat.cbSize.QuadPart;
            size_t readLen = (std::min)(total, (size_t)16 * 1024 * 1024);
            outBuf.resize(readLen);
            LARGE_INTEGER zero{};
            stream->Seek(zero, STREAM_SEEK_SET, nullptr);
            ULONG read = 0;
            if (SUCCEEDED(stream->Read(outBuf.data(), (ULONG)readLen, &read)) && read > 0) {
                outBuf.resize(read);
                return true;
            }
        }
    }
    if (filePath && *filePath) {
        HANDLE hFile = CreateFileW(filePath, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (hFile != INVALID_HANDLE_VALUE) {
            LARGE_INTEGER li;
            if (GetFileSizeEx(hFile, &li) && li.QuadPart > 0) {
                size_t total = (size_t)li.QuadPart;
                size_t readLen = (std::min)(total, (size_t)16 * 1024 * 1024);
                outBuf.resize(readLen);
                DWORD read = 0;
                ReadFile(hFile, outBuf.data(), (DWORD)readLen, &read, nullptr);
                CloseHandle(hFile);
                if (read > 0) {
                    outBuf.resize(read);
                    return true;
                }
            } else {
                CloseHandle(hFile);
            }
        }
    }
    return false;
}

} // namespace

HRESULT RenderDwgStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!stream || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;
    std::vector<uint8_t> buf;
    if (!ReadSourceBytes(nullptr, stream, buf)) return E_FAIL;
    return ExtractDwgPreview(buf.data(), buf.size(), width, height, outBitmap) ? S_OK : E_FAIL;
}

HRESULT RenderDwgToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!filePath || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;
    std::vector<uint8_t> buf;
    if (!ReadSourceBytes(filePath, nullptr, buf)) return E_FAIL;
    return ExtractDwgPreview(buf.data(), buf.size(), width, height, outBitmap) ? S_OK : E_FAIL;
}

HRESULT RenderDwgStreamToWindow(IStream* stream, HWND hwnd) {
    if (!stream || !IsWindow(hwnd)) return E_INVALIDARG;

    RECT rc{};
    GetClientRect(hwnd, &rc);
    UINT width = (UINT)(std::max)(1L, rc.right - rc.left);
    UINT height = (UINT)(std::max)(1L, rc.bottom - rc.top);

    HBITMAP bitmap = nullptr;
    HRESULT hr = RenderDwgStreamToBitmap(stream, width, height, &bitmap);
    if (FAILED(hr)) return hr;

    HDC windowDc = GetDC(hwnd);
    HDC memoryDc = CreateCompatibleDC(windowDc);
    HGDIOBJ old = SelectObject(memoryDc, bitmap);

    BITMAP bm{};
    GetObjectW(bitmap, sizeof(bm), &bm);

    HBRUSH bgBrush = CreateSolidBrush(RGB(26, 29, 32));
    FillRect(windowDc, &rc, bgBrush);
    DeleteObject(bgBrush);

    const int kPadX = 30;
    int availW = (std::max)(1, (int)width - (kPadX * 2));
    int availH = (std::max)(1, (int)height);

    float scale = (std::min)((float)availW / bm.bmWidth, (float)availH / bm.bmHeight);
    int destW = (int)(bm.bmWidth * scale);
    int destH = (int)(bm.bmHeight * scale);
    int destX = kPadX + (availW - destW) / 2;
    int destY = (availH - destH) / 2;

    BLENDFUNCTION bf{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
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

HRESULT RenderDwgToWindow(const wchar_t* filePath, HWND hwnd) {
    if (!filePath || !IsWindow(hwnd)) return E_INVALIDARG;
    ComPtr<IStream> stream;
    HRESULT hr = SHCreateStreamOnFileEx(filePath, STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL, FALSE,
                                        nullptr, &stream);
    if (FAILED(hr)) return hr;
    return RenderDwgStreamToWindow(stream.Get(), hwnd);
}
