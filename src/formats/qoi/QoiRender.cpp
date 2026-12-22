// SPDX-License-Identifier: MIT
// QoiRender.cpp: ShellThumbs thumbnail and preview renderer for qoi formats.
#include "QoiRender.h"
#include <vector>
#include <algorithm>
#include <shlwapi.h>

#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "shlwapi.lib")

static bool DecodeQoiBuffer(const uint8_t* bytes, size_t size, UINT& outW, UINT& outH,
                            std::vector<uint32_t>& outPixels) {
    if (!bytes || size < 14 + 8) return false;
    if (bytes[0] != 'q' || bytes[1] != 'o' || bytes[2] != 'i' || bytes[3] != 'f') return false;

    outW = (bytes[4] << 24) | (bytes[5] << 16) | (bytes[6] << 8) | bytes[7];
    outH = (bytes[8] << 24) | (bytes[9] << 16) | (bytes[10] << 8) | bytes[11];
    uint8_t channels = bytes[12];
    if (outW == 0 || outH == 0 || (channels != 3 && channels != 4)) return false;

    size_t totalPixels = (size_t)outW * outH;
    // One byte is at most a run of 62 pixels, so a small file can't hold a big picture whatever it says.
    if (outW > 65535 || outH > 65535 || totalPixels > 200'000'000 || totalPixels / 62 > size) return false;
    outPixels.resize(totalPixels);

    uint32_t index[64] = {0};
    uint8_t r = 0, g = 0, b = 0, a = 255;

    size_t p = 14;
    size_t pxIdx = 0;

    while (p < size - 8 && pxIdx < totalPixels) {
        uint8_t b1 = bytes[p++];
        if (b1 == 0xFE) { // QOI_OP_RGB
            r = bytes[p++];
            g = bytes[p++];
            b = bytes[p++];
        } else if (b1 == 0xFF) { // QOI_OP_RGBA
            r = bytes[p++];
            g = bytes[p++];
            b = bytes[p++];
            a = bytes[p++];
        } else if ((b1 & 0xC0) == 0x00) { // QOI_OP_INDEX
            uint32_t c = index[b1 & 0x3F];
            r = (c >> 16) & 0xFF;
            g = (c >> 8) & 0xFF;
            b = c & 0xFF;
            a = (c >> 24) & 0xFF;
        } else if ((b1 & 0xC0) == 0x40) { // QOI_OP_DIFF
            r += ((b1 >> 4) & 0x03) - 2;
            g += ((b1 >> 2) & 0x03) - 2;
            b += (b1 & 0x03) - 2;
        } else if ((b1 & 0xC0) == 0x80) { // QOI_OP_LUMA
            uint8_t b2 = bytes[p++];
            int vg = (b1 & 0x3F) - 32;
            r += (uint8_t)(vg - 8 + ((b2 >> 4) & 0x0F));
            g += (uint8_t)vg;
            b += (uint8_t)(vg - 8 + (b2 & 0x0F));
        } else if ((b1 & 0xC0) == 0xC0) { // QOI_OP_RUN
            int run = (b1 & 0x3F) + 1;
            uint32_t bgra = ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
            for (int i = 0; i < run && pxIdx < totalPixels; ++i) {
                outPixels[pxIdx++] = bgra;
            }
            continue;
        }

        uint32_t bgra = ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
        index[((r * 3 + g * 5 + b * 7 + a * 11) % 64)] = bgra;
        outPixels[pxIdx++] = bgra;
    }

    return pxIdx == totalPixels;
}

static HRESULT CreateBitmapFromQoiPixels(UINT w, UINT h, const std::vector<uint32_t>& pixels, HBITMAP* outBitmap) {
    if (w == 0 || h == 0 || pixels.size() < (size_t)w * h || !outBitmap) return E_FAIL;
    *outBitmap = nullptr;

    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = (LONG)w;
    bi.bmiHeader.biHeight = -(LONG)h; // Top-down DIB
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HDC hdc = GetDC(nullptr);
    HBITMAP hBmp = CreateDIBSection(hdc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, hdc);

    if (!hBmp || !bits) {
        if (hBmp) DeleteObject(hBmp);
        return E_FAIL;
    }

    std::memcpy(bits, pixels.data(), (size_t)w * h * 4);
    *outBitmap = hBmp;
    return S_OK;
}

HRESULT RenderQoiToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    (void)width;
    (void)height;
    if (!filePath || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;

    HANDLE hFile =
        CreateFileW(filePath, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return HRESULT_FROM_WIN32(GetLastError());

    LARGE_INTEGER liSize{};
    if (!GetFileSizeEx(hFile, &liSize) || liSize.QuadPart < 22 || liSize.QuadPart > 128 * 1024 * 1024) {
        CloseHandle(hFile);
        return E_FAIL;
    }

    std::vector<uint8_t> buffer((size_t)liSize.QuadPart);
    DWORD bytesRead = 0;
    if (!ReadFile(hFile, buffer.data(), (DWORD)buffer.size(), &bytesRead, nullptr) || bytesRead != buffer.size()) {
        CloseHandle(hFile);
        return E_FAIL;
    }
    CloseHandle(hFile);

    UINT qw = 0, qh = 0;
    std::vector<uint32_t> pixels;
    if (!DecodeQoiBuffer(buffer.data(), buffer.size(), qw, qh, pixels)) {
        return E_FAIL;
    }

    return CreateBitmapFromQoiPixels(qw, qh, pixels, outBitmap);
}

HRESULT RenderQoiStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    (void)width;
    (void)height;
    if (!stream || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;

    STATSTG stat{};
    if (FAILED(stream->Stat(&stat, STATFLAG_NONAME)) || stat.cbSize.QuadPart < 22 ||
        stat.cbSize.QuadPart > 128 * 1024 * 1024) {
        return E_FAIL;
    }

    LARGE_INTEGER zero{};
    stream->Seek(zero, STREAM_SEEK_SET, nullptr);

    std::vector<uint8_t> buffer((size_t)stat.cbSize.QuadPart);
    ULONG bytesRead = 0;
    if (FAILED(stream->Read(buffer.data(), (ULONG)buffer.size(), &bytesRead)) || bytesRead != buffer.size()) {
        return E_FAIL;
    }

    UINT qw = 0, qh = 0;
    std::vector<uint32_t> pixels;
    if (!DecodeQoiBuffer(buffer.data(), buffer.size(), qw, qh, pixels)) {
        return E_FAIL;
    }

    return CreateBitmapFromQoiPixels(qw, qh, pixels, outBitmap);
}

static HRESULT RenderBitmapToHwnd(HBITMAP bitmap, HWND hwnd) {
    if (!bitmap || !IsWindow(hwnd)) return E_INVALIDARG;

    RECT rc{};
    GetClientRect(hwnd, &rc);
    int width = (std::max)(1L, rc.right - rc.left);
    int height = (std::max)(1L, rc.bottom - rc.top);

    HDC windowDc = GetDC(hwnd);
    HDC memoryDc = CreateCompatibleDC(windowDc);
    HGDIOBJ old = SelectObject(memoryDc, bitmap);

    BITMAP bm{};
    GetObjectW(bitmap, sizeof(bm), &bm);

    // Standard dark/light neutral canvas
    HBRUSH bgBrush = CreateSolidBrush(RGB(24, 24, 24));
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

    SetStretchBltMode(windowDc, HALFTONE);
    StretchBlt(windowDc, destX, destY, destW, destH, memoryDc, 0, 0, bm.bmWidth, bm.bmHeight, SRCCOPY);

    SelectObject(memoryDc, old);
    DeleteDC(memoryDc);
    ReleaseDC(hwnd, windowDc);
    DeleteObject(bitmap);
    return S_OK;
}

HRESULT RenderQoiToWindow(const wchar_t* filePath, HWND hwnd) {
    if (!filePath || !IsWindow(hwnd)) return E_INVALIDARG;
    RECT rc{};
    GetClientRect(hwnd, &rc);
    UINT width = (UINT)(std::max)(1L, rc.right - rc.left);
    UINT height = (UINT)(std::max)(1L, rc.bottom - rc.top);

    HBITMAP bitmap = nullptr;
    HRESULT hr = RenderQoiToBitmap(filePath, width, height, &bitmap);
    if (FAILED(hr)) return hr;

    return RenderBitmapToHwnd(bitmap, hwnd);
}

HRESULT RenderQoiStreamToWindow(IStream* stream, HWND hwnd) {
    if (!stream || !IsWindow(hwnd)) return E_INVALIDARG;
    RECT rc{};
    GetClientRect(hwnd, &rc);
    UINT width = (UINT)(std::max)(1L, rc.right - rc.left);
    UINT height = (UINT)(std::max)(1L, rc.bottom - rc.top);

    HBITMAP bitmap = nullptr;
    HRESULT hr = RenderQoiStreamToBitmap(stream, width, height, &bitmap);
    if (FAILED(hr)) return hr;

    return RenderBitmapToHwnd(bitmap, hwnd);
}
