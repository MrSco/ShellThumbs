// SPDX-License-Identifier: MIT
// Rhino3dmRender.cpp: ShellThumbs thumbnail and preview renderer for rhino3dm formats.
#include "Rhino3dmRender.h"
#include <wincodec.h>
#include <shlwapi.h>
#include <wrl/client.h>
#include <vector>
#include <algorithm>
#include <cstdint>

extern "C" {
#include "../model3d/puff.h"
}

#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "gdi32.lib")

using Microsoft::WRL::ComPtr;

namespace {

static bool IsHostDarkMode() {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", 0,
                      KEY_READ, &hKey) == ERROR_SUCCESS) {
        DWORD val = 1;
        DWORD cb = sizeof(val);
        if (RegQueryValueExW(hKey, L"AppsUseLightTheme", nullptr, nullptr, reinterpret_cast<LPBYTE>(&val), &cb) ==
            ERROR_SUCCESS) {
            RegCloseKey(hKey);
            return val == 0;
        }
        RegCloseKey(hKey);
    }
    return false;
}

bool Extract3dmPreview(const uint8_t* p, size_t size, UINT reqW, UINT reqH, HBITMAP* outBitmap) {
    (void)reqW;
    (void)reqH;
    if (!p || size < 64 || !outBitmap) return false;
    *outBitmap = nullptr;

    // Check Rhino signature in first 32 bytes
    // e.g. "3D Geometry File Format"
    if (memcmp(p, "3D Geometry File Format", 23) != 0) return false;

    // Search for BITMAPINFOHEADER in first 64KB
    size_t searchLimit = (std::min)(size, (size_t)64 * 1024);
    for (size_t i = 32; i + 40 < searchLimit; ++i) {
        if (p[i] == 0x28 && p[i + 1] == 0 && p[i + 2] == 0 && p[i + 3] == 0) {
            int32_t w = *(int32_t*)&p[i + 4];
            int32_t h = *(int32_t*)&p[i + 8];
            int16_t planes = *(int16_t*)&p[i + 12];
            int16_t bpp = *(int16_t*)&p[i + 14];
            int32_t comp = *(int32_t*)&p[i + 16];

            if (w >= 16 && w <= 4096 && h >= 16 && h <= 4096 && planes == 1 && (bpp == 24 || bpp == 32) && comp == 0) {
                // Row stride in BMP
                uint32_t rowStride = ((w * (bpp / 8)) + 3) & ~3;
                uint32_t expectedLen = rowStride * h;

                // Look for zlib header 0x78 after offset i + 40
                size_t zlibStart = 0;
                for (size_t z = i + 40; z < i + 120 && z + 2 < size; ++z) {
                    if (p[z] == 0x78 && (p[z + 1] == 0xDA || p[z + 1] == 0x9C || p[z + 1] == 0x01)) {
                        zlibStart = z;
                        break;
                    }
                }

                std::vector<uint8_t> rawPixels;
                if (zlibStart > 0) {
                    rawPixels.resize(expectedLen);
                    unsigned long destLen = expectedLen;
                    unsigned long srcLen = (unsigned long)(size - (zlibStart + 2));
                    int r = puff(rawPixels.data(), &destLen, &p[zlibStart + 2], &srcLen);
                    if (r != 0 || destLen != expectedLen) {
                        continue;
                    }
                } else if (i + 40 + expectedLen <= size) {
                    rawPixels.assign(&p[i + 40], &p[i + 40 + expectedLen]);
                } else {
                    continue;
                }

                // Create 32-bit DIB section
                BITMAPINFO bi{};
                bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                bi.bmiHeader.biWidth = w;
                bi.bmiHeader.biHeight = h; // bottom-up or top-down
                bi.bmiHeader.biPlanes = 1;
                bi.bmiHeader.biBitCount = 32;
                bi.bmiHeader.biCompression = BI_RGB;

                void* bits = nullptr;
                HDC screenDC = GetDC(nullptr);
                HBITMAP hBmp = CreateDIBSection(screenDC, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
                ReleaseDC(nullptr, screenDC);

                if (hBmp && bits) {
                    uint32_t* dst = (uint32_t*)bits;
                    for (int y = 0; y < h; ++y) {
                        const uint8_t* srcRow = rawPixels.data() + y * rowStride;
                        uint32_t* dstRow = dst + y * w;
                        if (bpp == 24) {
                            for (int x = 0; x < w; ++x) {
                                uint8_t b = srcRow[x * 3 + 0];
                                uint8_t g = srcRow[x * 3 + 1];
                                uint8_t r = srcRow[x * 3 + 2];
                                dstRow[x] = (0xFF << 24) | (r << 16) | (g << 8) | b;
                            }
                        } else {
                            memcpy(dstRow, srcRow, w * 4);
                        }
                    }
                    *outBitmap = hBmp;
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
            size_t readLen = (std::min)(total, (size_t)32 * 1024 * 1024);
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
                size_t readLen = (std::min)(total, (size_t)32 * 1024 * 1024);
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

HRESULT Render3dmStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!stream || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;
    std::vector<uint8_t> buf;
    if (!ReadSourceBytes(nullptr, stream, buf)) return E_FAIL;
    return Extract3dmPreview(buf.data(), buf.size(), width, height, outBitmap) ? S_OK : E_FAIL;
}

HRESULT Render3dmToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!filePath || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;
    std::vector<uint8_t> buf;
    if (!ReadSourceBytes(filePath, nullptr, buf)) return E_FAIL;
    return Extract3dmPreview(buf.data(), buf.size(), width, height, outBitmap) ? S_OK : E_FAIL;
}

HRESULT Render3dmStreamToWindow(IStream* stream, HWND hwnd) {
    if (!stream || !IsWindow(hwnd)) return E_INVALIDARG;

    RECT rc{};
    GetClientRect(hwnd, &rc);
    UINT width = (UINT)(std::max)(1L, rc.right - rc.left);
    UINT height = (UINT)(std::max)(1L, rc.bottom - rc.top);

    HBITMAP bitmap = nullptr;
    HRESULT hr = Render3dmStreamToBitmap(stream, width, height, &bitmap);
    if (FAILED(hr)) return hr;

    HDC windowDc = GetDC(hwnd);
    HDC memoryDc = CreateCompatibleDC(windowDc);
    HGDIOBJ old = SelectObject(memoryDc, bitmap);

    BITMAP bm{};
    GetObjectW(bitmap, sizeof(bm), &bm);

    HBRUSH bgBrush = CreateSolidBrush(IsHostDarkMode() ? RGB(32, 32, 32) : RGB(243, 243, 243));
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

HRESULT Render3dmToWindow(const wchar_t* filePath, HWND hwnd) {
    if (!filePath || !IsWindow(hwnd)) return E_INVALIDARG;
    ComPtr<IStream> stream;
    HRESULT hr = SHCreateStreamOnFileEx(filePath, STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL, FALSE,
                                        nullptr, &stream);
    if (FAILED(hr)) return hr;
    return Render3dmStreamToWindow(stream.Get(), hwnd);
}
