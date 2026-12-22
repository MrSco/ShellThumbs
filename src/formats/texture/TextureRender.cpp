// SPDX-License-Identifier: MIT
// TextureRender.cpp: ShellThumbs thumbnail and preview renderer for texture formats.
#include "TextureRender.h"
#include <windows.h>
#include <wincodec.h>
#include <shlwapi.h>
#include <wrl/client.h>
#include <vector>
#include <algorithm>
#include <cstdint>
#include <cstring>

#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")

using Microsoft::WRL::ComPtr;

namespace ShellThumbs {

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

#pragma pack(push, 1)
struct TgaHeader {
    uint8_t idLength;
    uint8_t colorMapType;
    uint8_t imageType;
    uint16_t colorMapOrigin;
    uint16_t colorMapLength;
    uint8_t colorMapDepth;
    uint16_t xOrigin;
    uint16_t yOrigin;
    uint16_t width;
    uint16_t height;
    uint8_t bitsPerPixel;
    uint8_t imageDescriptor;
};

struct DdsPixelFormat {
    uint32_t dwSize;
    uint32_t dwFlags;
    uint32_t dwFourCC;
    uint32_t dwRGBBitCount;
    uint32_t dwRBitMask;
    uint32_t dwGBitMask;
    uint32_t dwBBitMask;
    uint32_t dwABitMask;
};

struct DdsHeader {
    uint32_t dwMagic;
    uint32_t dwSize;
    uint32_t dwFlags;
    uint32_t dwHeight;
    uint32_t dwWidth;
    uint32_t dwPitchOrLinearSize;
    uint32_t dwDepth;
    uint32_t dwMipMapCount;
    uint32_t dwReserved1[11];
    DdsPixelFormat ddspf;
    uint32_t dwCaps;
    uint32_t dwCaps2;
    uint32_t dwCaps3;
    uint32_t dwCaps4;
    uint32_t dwReserved2;
};
#pragma pack(pop)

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
    std::vector<uint8_t> buf(65536);
    out.clear();
    ULONG bytesRead = 0;
    while (SUCCEEDED(stream->Read(buf.data(), static_cast<ULONG>(buf.size()), &bytesRead)) && bytesRead > 0) {
        out.insert(out.end(), buf.begin(), buf.begin() + bytesRead);
    }
    return !out.empty();
}

HRESULT CreateBitmapFromRgba(const uint32_t* srcPixels, uint32_t srcW, uint32_t srcH, UINT reqW, UINT reqH,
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

    // High quality bilinear or nearest-neighbor resample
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

            uint32_t b = static_cast<uint32_t>(getB(c00) * w00 + getB(c10) * w10 + getB(c01) * w01 + getB(c11) * w11);
            uint32_t g = static_cast<uint32_t>(getG(c00) * w00 + getG(c10) * w10 + getG(c01) * w01 + getG(c11) * w11);
            uint32_t r = static_cast<uint32_t>(getR(c00) * w00 + getR(c10) * w10 + getR(c01) * w01 + getR(c11) * w11);
            uint32_t a = static_cast<uint32_t>(getA(c00) * w00 + getA(c10) * w10 + getA(c01) * w01 + getA(c11) * w11);

            destPixels[dy * targetW + dx] = (a << 24) | (r << 16) | (g << 8) | b;
        }
    }

    *outBitmap = hBmp;
    return S_OK;
}

// ─────────────────────────────────────────────────────────────────────────────
// TGA Decoder
// ─────────────────────────────────────────────────────────────────────────────
bool DecodeTga(const uint8_t* data, size_t size, std::vector<uint32_t>& outBgra, uint32_t& outW, uint32_t& outH) {
    if (!data || size < sizeof(TgaHeader)) return false;

    const auto* hdr = reinterpret_cast<const TgaHeader*>(data);
    outW = hdr->width;
    outH = hdr->height;
    if (outW == 0 || outH == 0 || outW > 16384 || outH > 16384) return false;
    // Two bytes are at most 128 pixels: a small file can't hold a big picture, whatever it says.
    if ((size_t)outW * outH / 128 > size) return false;

    size_t offset = sizeof(TgaHeader) + hdr->idLength;
    if (hdr->colorMapType != 0) {
        offset += (hdr->colorMapLength * hdr->colorMapDepth + 7) / 8;
    }
    if (offset >= size) return false;

    outBgra.resize(outW * outH);
    bool topDown = (hdr->imageDescriptor & 0x20) != 0;
    int bpp = hdr->bitsPerPixel;

    if (hdr->imageType == 2 || hdr->imageType == 3) {
        // Uncompressed true-color or grayscale
        size_t bytesPerPixel = bpp / 8;
        if (bytesPerPixel < 1 || offset + (outW * outH * bytesPerPixel) > size) return false;

        const uint8_t* p = data + offset;
        for (uint32_t y = 0; y < outH; ++y) {
            uint32_t destY = topDown ? y : (outH - 1 - y);
            for (uint32_t x = 0; x < outW; ++x) {
                uint8_t b = 0, g = 0, r = 0, a = 255;
                if (bpp == 32) {
                    b = *p++;
                    g = *p++;
                    r = *p++;
                    a = *p++;
                } else if (bpp == 24) {
                    b = *p++;
                    g = *p++;
                    r = *p++;
                } else if (bpp == 8) {
                    b = g = r = *p++;
                }
                outBgra[destY * outW + x] = (a << 24) | (r << 16) | (g << 8) | b;
            }
        }
        return true;
    } else if (hdr->imageType == 10 || hdr->imageType == 11) {
        // RLE true-color or grayscale
        size_t bytesPerPixel = bpp / 8;
        if (bytesPerPixel < 1) return false;

        const uint8_t* p = data + offset;
        const uint8_t* end = data + size;
        uint32_t pixelCount = outW * outH;
        uint32_t currentPixel = 0;

        std::vector<uint32_t> temp(pixelCount);

        while (currentPixel < pixelCount && p < end) {
            uint8_t packetHeader = *p++;
            uint32_t count = (packetHeader & 0x7F) + 1;

            if (packetHeader & 0x80) {
                // RLE packet
                if (p + bytesPerPixel > end) break;
                uint8_t b = 0, g = 0, r = 0, a = 255;
                if (bpp == 32) {
                    b = p[0];
                    g = p[1];
                    r = p[2];
                    a = p[3];
                } else if (bpp == 24) {
                    b = p[0];
                    g = p[1];
                    r = p[2];
                } else if (bpp == 8) {
                    b = g = r = p[0];
                }
                p += bytesPerPixel;
                uint32_t color = (a << 24) | (r << 16) | (g << 8) | b;
                for (uint32_t i = 0; i < count && currentPixel < pixelCount; ++i) {
                    temp[currentPixel++] = color;
                }
            } else {
                // Raw packet
                if (p + (count * bytesPerPixel) > end) break;
                for (uint32_t i = 0; i < count && currentPixel < pixelCount; ++i) {
                    uint8_t b = 0, g = 0, r = 0, a = 255;
                    if (bpp == 32) {
                        b = *p++;
                        g = *p++;
                        r = *p++;
                        a = *p++;
                    } else if (bpp == 24) {
                        b = *p++;
                        g = *p++;
                        r = *p++;
                    } else if (bpp == 8) {
                        b = g = r = *p++;
                    }
                    temp[currentPixel++] = (a << 24) | (r << 16) | (g << 8) | b;
                }
            }
        }

        for (uint32_t y = 0; y < outH; ++y) {
            uint32_t destY = topDown ? y : (outH - 1 - y);
            std::memcpy(&outBgra[destY * outW], &temp[y * outW], outW * sizeof(uint32_t));
        }
        return true;
    }

    return false;
}

// ─────────────────────────────────────────────────────────────────────────────
// DDS Decoder (DXT1, DXT3, DXT5, and Uncompressed BGRA/RGBA)
// ─────────────────────────────────────────────────────────────────────────────
inline void DecompressBc1Block(const uint8_t* block, uint32_t* out4x4, uint32_t stride) {
    uint16_t c0 = block[0] | (block[1] << 8);
    uint16_t c1 = block[2] | (block[3] << 8);

    uint8_t r0 = ((c0 >> 11) & 0x1F) * 255 / 31;
    uint8_t g0 = ((c0 >> 5) & 0x3F) * 255 / 63;
    uint8_t b0 = (c0 & 0x1F) * 255 / 31;

    uint8_t r1 = ((c1 >> 11) & 0x1F) * 255 / 31;
    uint8_t g1 = ((c1 >> 5) & 0x3F) * 255 / 63;
    uint8_t b1 = (c1 & 0x1F) * 255 / 31;

    uint32_t palette[4];
    palette[0] = 0xFF000000 | (r0 << 16) | (g0 << 8) | b0;
    palette[1] = 0xFF000000 | (r1 << 16) | (g1 << 8) | b1;

    if (c0 > c1) {
        palette[2] = 0xFF000000 | (((2 * r0 + r1) / 3) << 16) | (((2 * g0 + g1) / 3) << 8) | ((2 * b0 + b1) / 3);
        palette[3] = 0xFF000000 | (((r0 + 2 * r1) / 3) << 16) | (((g0 + 2 * g1) / 3) << 8) | ((b0 + 2 * b1) / 3);
    } else {
        palette[2] = 0xFF000000 | (((r0 + r1) / 2) << 16) | (((g0 + g1) / 2) << 8) | ((b0 + b1) / 2);
        palette[3] = 0x00000000; // Transparent
    }

    uint32_t table = block[4] | (block[5] << 8) | (block[6] << 16) | (block[7] << 24);
    for (int y = 0; y < 4; ++y) {
        for (int x = 0; x < 4; ++x) {
            uint8_t code = (table >> ((y * 4 + x) * 2)) & 0x03;
            out4x4[y * stride + x] = palette[code];
        }
    }
}

inline void DecompressBc3Block(const uint8_t* block, uint32_t* out4x4, uint32_t stride) {
    uint8_t a0 = block[0];
    uint8_t a1 = block[1];
    uint8_t alphaPalette[8];
    alphaPalette[0] = a0;
    alphaPalette[1] = a1;

    if (a0 > a1) {
        for (int i = 1; i <= 6; ++i)
            alphaPalette[i + 1] = static_cast<uint8_t>(((7 - i) * a0 + i * a1) / 7);
    } else {
        for (int i = 1; i <= 4; ++i)
            alphaPalette[i + 1] = static_cast<uint8_t>(((5 - i) * a0 + i * a1) / 5);
        alphaPalette[6] = 0;
        alphaPalette[7] = 255;
    }

    uint64_t aTable = 0;
    for (int i = 0; i < 6; ++i)
        aTable |= (static_cast<uint64_t>(block[2 + i]) << (i * 8));

    DecompressBc1Block(block + 8, out4x4, stride);

    for (int y = 0; y < 4; ++y) {
        for (int x = 0; x < 4; ++x) {
            uint8_t aCode = (aTable >> ((y * 4 + x) * 3)) & 0x07;
            uint32_t alpha = alphaPalette[aCode];
            out4x4[y * stride + x] = (out4x4[y * stride + x] & 0x00FFFFFF) | (alpha << 24);
        }
    }
}

bool DecodeDds(const uint8_t* data, size_t size, std::vector<uint32_t>& outBgra, uint32_t& outW, uint32_t& outH) {
    if (!data || size < sizeof(DdsHeader)) return false;
    const auto* hdr = reinterpret_cast<const DdsHeader*>(data);
    if (hdr->dwMagic != 0x20534444) return false; // 'DDS '

    outW = hdr->dwWidth;
    outH = hdr->dwHeight;
    if (outW == 0 || outH == 0 || outW > 16384 || outH > 16384) return false;
    if ((size_t)outW * outH / 2 > size) return false; // the tightest format has two pixels in a byte

    const uint8_t* src = data + sizeof(DdsHeader);
    size_t srcRemaining = size - sizeof(DdsHeader);
    outBgra.resize(outW * outH);

    // DXT1 / BC1
    if (hdr->ddspf.dwFourCC == 0x31545844) {
        uint32_t blocksX = (outW + 3) / 4;
        uint32_t blocksY = (outH + 3) / 4;
        if (srcRemaining < blocksX * blocksY * 8) return false;

        std::vector<uint32_t> blockOut(16);
        for (uint32_t by = 0; by < blocksY; ++by) {
            for (uint32_t bx = 0; bx < blocksX; ++bx) {
                DecompressBc1Block(src, blockOut.data(), 4);
                src += 8;

                for (uint32_t y = 0; y < 4; ++y) {
                    uint32_t py = by * 4 + y;
                    if (py >= outH) continue;
                    for (uint32_t x = 0; x < 4; ++x) {
                        uint32_t px = bx * 4 + x;
                        if (px >= outW) continue;
                        outBgra[py * outW + px] = blockOut[y * 4 + x];
                    }
                }
            }
        }
        return true;
    }
    // DXT5 / BC3
    else if (hdr->ddspf.dwFourCC == 0x35545844) {
        uint32_t blocksX = (outW + 3) / 4;
        uint32_t blocksY = (outH + 3) / 4;
        if (srcRemaining < blocksX * blocksY * 16) return false;

        std::vector<uint32_t> blockOut(16);
        for (uint32_t by = 0; by < blocksY; ++by) {
            for (uint32_t bx = 0; bx < blocksX; ++bx) {
                DecompressBc3Block(src, blockOut.data(), 4);
                src += 16;

                for (uint32_t y = 0; y < 4; ++y) {
                    uint32_t py = by * 4 + y;
                    if (py >= outH) continue;
                    for (uint32_t x = 0; x < 4; ++x) {
                        uint32_t px = bx * 4 + x;
                        if (px >= outW) continue;
                        outBgra[py * outW + px] = blockOut[y * 4 + x];
                    }
                }
            }
        }
        return true;
    }
    // Uncompressed 32bpp RGBA / BGRA
    else if ((hdr->ddspf.dwFlags & 0x40) && hdr->ddspf.dwRGBBitCount == 32) {
        if (srcRemaining < outW * outH * 4) return false;
        std::memcpy(outBgra.data(), src, outW * outH * 4);
        return true;
    }

    return false;
}

} // namespace

HRESULT RenderTextureStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!stream || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;

    std::vector<uint8_t> data;
    if (!ReadFullStream(stream, data)) return E_FAIL;

    std::vector<uint32_t> bgra;
    uint32_t imgW = 0, imgH = 0;

    // Check DDS magic
    if (data.size() >= 4 && data[0] == 'D' && data[1] == 'D' && data[2] == 'S' && data[3] == ' ') {
        if (!DecodeDds(data.data(), data.size(), bgra, imgW, imgH)) return E_FAIL;
    } else {
        // Try TGA
        if (!DecodeTga(data.data(), data.size(), bgra, imgW, imgH)) return E_FAIL;
    }

    return CreateBitmapFromRgba(bgra.data(), imgW, imgH, width, height, outBitmap);
}

HRESULT RenderTextureToBitmap(LPCWSTR filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!filePath || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;

    ComPtr<IStream> stream;
    HRESULT hr = SHCreateStreamOnFileEx(filePath, STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL, FALSE,
                                        nullptr, &stream);
    if (FAILED(hr)) return hr;

    return RenderTextureStreamToBitmap(stream.Get(), width, height, outBitmap);
}

HRESULT RenderTextureStreamToWindow(IStream* stream, HWND hwnd) {
    if (!stream || !IsWindow(hwnd)) return E_INVALIDARG;
    RECT rc{};
    GetClientRect(hwnd, &rc);
    int width = rc.right - rc.left;
    int height = rc.bottom - rc.top;
    if (width <= 0 || height <= 0) return S_OK;

    HBITMAP bitmap = nullptr;
    HRESULT hr = RenderTextureStreamToBitmap(stream, static_cast<UINT>(width), static_cast<UINT>(height), &bitmap);
    if (FAILED(hr) || !bitmap) return hr;

    HDC windowDc = GetDC(hwnd);
    HDC memoryDc = CreateCompatibleDC(windowDc);
    HGDIOBJ old = SelectObject(memoryDc, bitmap);

    BITMAP bm{};
    GetObjectW(bitmap, sizeof(bm), &bm);

    HBRUSH bgBrush = CreateSolidBrush(IsHostDarkMode() ? RGB(32, 32, 32) : RGB(243, 243, 243));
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
    DeleteObject(bitmap);
    return S_OK;
}

HRESULT RenderTextureToWindow(LPCWSTR filePath, HWND hwnd) {
    if (!filePath || !IsWindow(hwnd)) return E_INVALIDARG;
    ComPtr<IStream> stream;
    HRESULT hr = SHCreateStreamOnFileEx(filePath, STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL, FALSE,
                                        nullptr, &stream);
    if (FAILED(hr)) return hr;

    return RenderTextureStreamToWindow(stream.Get(), hwnd);
}

} // namespace ShellThumbs
