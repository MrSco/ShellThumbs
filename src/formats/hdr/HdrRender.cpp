// SPDX-License-Identifier: MIT
// HdrRender.cpp: ShellThumbs thumbnail and preview renderer for hdr formats.
#include "HdrRender.h"
#include <windows.h>
#include <shlwapi.h>
#include <wrl/client.h>
#include <vector>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")

#define STB_IMAGE_IMPLEMENTATION
#include "../../../third_party/stb/stb_image.h"

#define TINYEXR_USE_MINIZ 0
#define TINYEXR_USE_STB_ZLIB 1
#define TINYEXR_IMPLEMENTATION
extern "C" unsigned char* stbi_zlib_compress(unsigned char* data, int data_len, int* out_len, int quality) {
    (void)data;
    (void)data_len;
    (void)quality;
    if (out_len) *out_len = 0;
    return nullptr;
}
#pragma warning(push)
#pragma warning(disable : 4245 4702)
#include "../../../third_party/tinyexr/tinyexr.h"
#pragma warning(pop)

using Microsoft::WRL::ComPtr;

namespace ShellThumbs {

namespace {

// ACES filmic tonemapping curve
inline float ACESFilm(float x) {
    float a = 2.51f;
    float b = 0.03f;
    float c = 2.43f;
    float d = 0.59f;
    float e = 0.14f;
    return (std::clamp)((x * (a * x + b)) / (x * (c * x + d) + e), 0.0f, 1.0f);
}

// Linear to sRGB transfer function
inline float LinearTosRGB(float val) {
    if (val <= 0.0031308f) return val * 12.92f;
    return 1.055f * std::pow(val, 1.0f / 2.4f) - 0.055f;
}

inline uint8_t FloatToByte(float f) {
    float s = LinearTosRGB(ACESFilm(f));
    return static_cast<uint8_t>((std::clamp)(static_cast<int>(s * 255.0f + 0.5f), 0, 255));
}

bool ReadFullStream(IStream* stream, std::vector<uint8_t>& out) {
    if (!stream) return false;
    LARGE_INTEGER zero{};
    stream->Seek(zero, STREAM_SEEK_SET, nullptr);

    STATSTG stat{};
    if (SUCCEEDED(stream->Stat(&stat, STATFLAG_NONAME)) && stat.cbSize.QuadPart > 0) {
        size_t sz = static_cast<size_t>(stat.cbSize.QuadPart);
        out.resize(sz);
        ULONG read = 0;
        stream->Read(out.data(), static_cast<ULONG>(sz), &read);
        out.resize(read);
        return !out.empty();
    }

    constexpr ULONG chunkSize = 65536;
    std::vector<uint8_t> buffer(chunkSize);
    ULONG bytesRead = 0;
    while (SUCCEEDED(stream->Read(buffer.data(), chunkSize, &bytesRead)) && bytesRead > 0) {
        out.insert(out.end(), buffer.begin(), buffer.begin() + bytesRead);
    }
    return !out.empty();
}

HRESULT CreateBitmapFromBgra(const uint32_t* srcPixels, uint32_t srcW, uint32_t srcH, UINT reqW, UINT reqH,
                             HBITMAP* outBitmap) {
    if (!srcPixels || !srcW || !srcH || !outBitmap) return E_INVALIDARG;

    UINT targetW = srcW;
    UINT targetH = srcH;
    if (reqW > 0 && reqH > 0 && (srcW > reqW || srcH > reqH)) {
        float scale = (std::min)(static_cast<float>(reqW) / srcW, static_cast<float>(reqH) / srcH);
        targetW = (std::max)(1U, static_cast<UINT>(srcW * scale));
        targetH = (std::max)(1U, static_cast<UINT>(srcH * scale));
    }

    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = static_cast<LONG>(targetW);
    bi.bmiHeader.biHeight = -static_cast<LONG>(targetH); // top-down
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HDC screenDC = GetDC(nullptr);
    HBITMAP hBmp = CreateDIBSection(screenDC, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screenDC);
    if (!hBmp || !bits) return E_FAIL;

    auto* destPixels = static_cast<uint32_t*>(bits);

    if (targetW == srcW && targetH == srcH) {
        std::memcpy(destPixels, srcPixels, srcW * srcH * sizeof(uint32_t));
    } else {
        // High quality bilinear resample
        for (UINT dy = 0; dy < targetH; ++dy) {
            float sy = (static_cast<float>(dy) + 0.5f) * srcH / targetH - 0.5f;
            int y0 = (std::clamp)(static_cast<int>(floorf(sy)), 0, static_cast<int>(srcH - 1));
            int y1 = (std::min)(y0 + 1, static_cast<int>(srcH - 1));
            float fy = sy - floorf(sy);

            for (UINT dx = 0; dx < targetW; ++dx) {
                float sx = (static_cast<float>(dx) + 0.5f) * srcW / targetW - 0.5f;
                int x0 = (std::clamp)(static_cast<int>(floorf(sx)), 0, static_cast<int>(srcW - 1));
                int x1 = (std::min)(x0 + 1, static_cast<int>(srcW - 1));
                float fx = sx - floorf(sx);

                uint32_t c00 = srcPixels[y0 * srcW + x0];
                uint32_t c10 = srcPixels[y0 * srcW + x1];
                uint32_t c01 = srcPixels[y1 * srcW + x0];
                uint32_t c11 = srcPixels[y1 * srcW + x1];

                auto getB = [](uint32_t c) { return c & 0xFF; };
                auto getG = [](uint32_t c) { return (c >> 8) & 0xFF; };
                auto getR = [](uint32_t c) { return (c >> 16) & 0xFF; };
                auto getA = [](uint32_t c) { return (c >> 24) & 0xFF; };

                float w00 = (1.0f - fx) * (1.0f - fy);
                float w10 = fx * (1.0f - fy);
                float w01 = (1.0f - fx) * fy;
                float w11 = fx * fy;

                uint32_t b =
                    static_cast<uint32_t>(getB(c00) * w00 + getB(c10) * w10 + getB(c01) * w01 + getB(c11) * w11 + 0.5f);
                uint32_t g =
                    static_cast<uint32_t>(getG(c00) * w00 + getG(c10) * w10 + getG(c01) * w01 + getG(c11) * w11 + 0.5f);
                uint32_t r =
                    static_cast<uint32_t>(getR(c00) * w00 + getR(c10) * w10 + getR(c01) * w01 + getR(c11) * w11 + 0.5f);
                uint32_t a =
                    static_cast<uint32_t>(getA(c00) * w00 + getA(c10) * w10 + getA(c01) * w01 + getA(c11) * w11 + 0.5f);

                destPixels[dy * targetW + dx] = (a << 24) | (r << 16) | (g << 8) | b;
            }
        }
    }

    *outBitmap = hBmp;
    return S_OK;
}

HRESULT RenderBitmapToHwnd(HBITMAP bitmap, HWND hwnd) {
    if (!bitmap || !IsWindow(hwnd)) return E_INVALIDARG;

    RECT rc{};
    GetClientRect(hwnd, &rc);
    int width = rc.right - rc.left;
    int height = rc.bottom - rc.top;
    if (width <= 0 || height <= 0) return S_OK;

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

    SetStretchBltMode(windowDc, HALFTONE);
    StretchBlt(windowDc, destX, destY, destW, destH, memoryDc, 0, 0, bm.bmWidth, bm.bmHeight, SRCCOPY);

    SelectObject(memoryDc, old);
    DeleteDC(memoryDc);
    ReleaseDC(hwnd, windowDc);
    return S_OK;
}

bool DecodeHdrData(const uint8_t* data, size_t size, std::vector<uint32_t>& outBgra, uint32_t& outW, uint32_t& outH) {
    if (!data || size < 16 || size > static_cast<size_t>((std::numeric_limits<int>::max)())) return false;

    int w = 0, h = 0, ch = 0;
    float* pixels = stbi_loadf_from_memory(data, static_cast<int>(size), &w, &h, &ch, 4);
    if (!pixels || w <= 0 || h <= 0) {
        if (pixels) stbi_image_free(pixels);
        return false;
    }

    const size_t pixelCount = static_cast<size_t>(w) * static_cast<size_t>(h);
    if (pixelCount > 256ULL * 1024ULL * 1024ULL) {
        stbi_image_free(pixels);
        return false;
    }
    outW = static_cast<uint32_t>(w);
    outH = static_cast<uint32_t>(h);
    outBgra.resize(pixelCount);

    for (size_t i = 0; i < outBgra.size(); ++i) {
        uint8_t r = FloatToByte(pixels[i * 4 + 0]);
        uint8_t g = FloatToByte(pixels[i * 4 + 1]);
        uint8_t b = FloatToByte(pixels[i * 4 + 2]);
        uint8_t a = 255;
        outBgra[i] = (a << 24) | (r << 16) | (g << 8) | b;
    }

    stbi_image_free(pixels);
    return true;
}

bool DecodeExrData(const uint8_t* data, size_t size, std::vector<uint32_t>& outBgra, uint32_t& outW, uint32_t& outH) {
    if (!data || size < 16) return false;

    float* out_rgba = nullptr;
    int w = 0, h = 0;
    const char* err = nullptr;
    int ret = LoadEXRFromMemory(&out_rgba, &w, &h, data, size, &err);
    if (ret != TINYEXR_SUCCESS || !out_rgba || w <= 0 || h <= 0) {
        if (err) FreeEXRErrorMessage(err);
        if (out_rgba) free(out_rgba);
        return false;
    }

    const size_t pixelCount = static_cast<size_t>(w) * static_cast<size_t>(h);
    if (pixelCount > 256ULL * 1024ULL * 1024ULL) {
        free(out_rgba);
        return false;
    }
    outW = static_cast<uint32_t>(w);
    outH = static_cast<uint32_t>(h);
    outBgra.resize(pixelCount);

    for (size_t i = 0; i < outBgra.size(); ++i) {
        uint8_t r = FloatToByte(out_rgba[i * 4 + 0]);
        uint8_t g = FloatToByte(out_rgba[i * 4 + 1]);
        uint8_t b = FloatToByte(out_rgba[i * 4 + 2]);
        uint8_t a = 255;
        outBgra[i] = (a << 24) | (r << 16) | (g << 8) | b;
    }

    free(out_rgba);
    return true;
}

} // namespace

// ============================================================================
// HDR Implementations
// ============================================================================

HRESULT RenderHdrStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!stream || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;

    std::vector<uint8_t> data;
    if (!ReadFullStream(stream, data)) return E_FAIL;

    std::vector<uint32_t> bgra;
    uint32_t imgW = 0, imgH = 0;
    if (!DecodeHdrData(data.data(), data.size(), bgra, imgW, imgH)) return E_FAIL;

    return CreateBitmapFromBgra(bgra.data(), imgW, imgH, width, height, outBitmap);
}

HRESULT RenderHdrToBitmap(LPCWSTR filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!filePath || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;

    ComPtr<IStream> stream;
    HRESULT hr = SHCreateStreamOnFileEx(filePath, STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL, FALSE,
                                        nullptr, &stream);
    if (FAILED(hr)) return hr;

    return RenderHdrStreamToBitmap(stream.Get(), width, height, outBitmap);
}

HRESULT RenderHdrStreamToWindow(IStream* stream, HWND hwnd) {
    if (!stream || !IsWindow(hwnd)) return E_INVALIDARG;

    HBITMAP bitmap = nullptr;
    HRESULT hr = RenderHdrStreamToBitmap(stream, 0, 0, &bitmap);
    if (FAILED(hr) || !bitmap) return hr;

    hr = RenderBitmapToHwnd(bitmap, hwnd);
    DeleteObject(bitmap);
    return hr;
}

HRESULT RenderHdrToWindow(LPCWSTR filePath, HWND hwnd) {
    if (!filePath || !IsWindow(hwnd)) return E_INVALIDARG;

    ComPtr<IStream> stream;
    HRESULT hr = SHCreateStreamOnFileEx(filePath, STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL, FALSE,
                                        nullptr, &stream);
    if (FAILED(hr)) return hr;

    return RenderHdrStreamToWindow(stream.Get(), hwnd);
}

// ============================================================================
// EXR Implementations
// ============================================================================

HRESULT RenderExrStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!stream || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;

    std::vector<uint8_t> data;
    if (!ReadFullStream(stream, data)) return E_FAIL;

    std::vector<uint32_t> bgra;
    uint32_t imgW = 0, imgH = 0;
    if (!DecodeExrData(data.data(), data.size(), bgra, imgW, imgH)) return E_FAIL;

    return CreateBitmapFromBgra(bgra.data(), imgW, imgH, width, height, outBitmap);
}

HRESULT RenderExrToBitmap(LPCWSTR filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!filePath || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;

    ComPtr<IStream> stream;
    HRESULT hr = SHCreateStreamOnFileEx(filePath, STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL, FALSE,
                                        nullptr, &stream);
    if (FAILED(hr)) return hr;

    return RenderExrStreamToBitmap(stream.Get(), width, height, outBitmap);
}

HRESULT RenderExrStreamToWindow(IStream* stream, HWND hwnd) {
    if (!stream || !IsWindow(hwnd)) return E_INVALIDARG;

    HBITMAP bitmap = nullptr;
    HRESULT hr = RenderExrStreamToBitmap(stream, 0, 0, &bitmap);
    if (FAILED(hr) || !bitmap) return hr;

    hr = RenderBitmapToHwnd(bitmap, hwnd);
    DeleteObject(bitmap);
    return hr;
}

HRESULT RenderExrToWindow(LPCWSTR filePath, HWND hwnd) {
    if (!filePath || !IsWindow(hwnd)) return E_INVALIDARG;

    ComPtr<IStream> stream;
    HRESULT hr = SHCreateStreamOnFileEx(filePath, STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL, FALSE,
                                        nullptr, &stream);
    if (FAILED(hr)) return hr;

    return RenderExrStreamToWindow(stream.Get(), hwnd);
}

} // namespace ShellThumbs
