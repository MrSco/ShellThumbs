// SPDX-License-Identifier: MIT
// ApngRender.cpp: ShellThumbs thumbnail and preview renderer for apng formats.
#include "ApngRender.h"
#include <wincodec.h>
#include <shlwapi.h>
#include <wrl/client.h>
#include <vector>
#include <memory>
#include <algorithm>
#include <cstring>
#include <span>

#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")

using Microsoft::WRL::ComPtr;

namespace {

static const wchar_t* APNG_PREVIEW_WINDOW_CLASS = L"ShellThumbsApngPreviewWindowClass";

struct ApngFrame {
    HBITMAP hBitmap{nullptr};
    UINT delayMs{100};
    int width{0};
    int height{0};
};

static bool IsApngHostDarkMode() {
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

struct ApngPreviewState {
    std::vector<ApngFrame> frames;
    UINT currentFrame{0};
    HBRUSH bgBrush{nullptr};

    ApngPreviewState() { bgBrush = CreateSolidBrush(IsApngHostDarkMode() ? RGB(25, 25, 25) : RGB(255, 255, 255)); }

    ~ApngPreviewState() {
        for (auto& f : frames) {
            if (f.hBitmap) {
                DeleteObject(f.hBitmap);
                f.hBitmap = nullptr;
            }
        }
        if (bgBrush) {
            DeleteObject(bgBrush);
            bgBrush = nullptr;
        }
    }
};

static void PaintApngState(HWND hwnd, HDC hdc, ApngPreviewState* state) {
    if (!state || state->frames.empty()) return;

    RECT rc;
    GetClientRect(hwnd, &rc);
    int clientW = rc.right - rc.left;
    int clientH = rc.bottom - rc.top;

    if (clientW <= 0 || clientH <= 0) return;

    HDC memDC = CreateCompatibleDC(hdc);
    HBITMAP memBmp = CreateCompatibleBitmap(hdc, clientW, clientH);
    HGDIOBJ oldMemBmp = SelectObject(memDC, memBmp);

    FillRect(memDC, &rc, state->bgBrush);

    const auto& curFrame = state->frames[state->currentFrame];
    if (curFrame.hBitmap && curFrame.width > 0 && curFrame.height > 0) {
        HDC frameDC = CreateCompatibleDC(hdc);
        HGDIOBJ oldFrameBmp = SelectObject(frameDC, curFrame.hBitmap);

        float scale = (std::min)((float)clientW / (float)curFrame.width, (float)clientH / (float)curFrame.height);
        int drawW = (std::max)(1, (int)(curFrame.width * scale));
        int drawH = (std::max)(1, (int)(curFrame.height * scale));
        int dstX = (clientW - drawW) / 2;
        int dstY = (clientH - drawH) / 2;

        SetStretchBltMode(memDC, HALFTONE);
        SetBrushOrgEx(memDC, 0, 0, nullptr);
        StretchBlt(memDC, dstX, dstY, drawW, drawH, frameDC, 0, 0, curFrame.width, curFrame.height, SRCCOPY);

        SelectObject(frameDC, oldFrameBmp);
        DeleteDC(frameDC);
    }

    BitBlt(hdc, 0, 0, clientW, clientH, memDC, 0, 0, SRCCOPY);
    SelectObject(memDC, oldMemBmp);
    DeleteObject(memBmp);
    DeleteDC(memDC);
}

static LRESULT CALLBACK ApngPreviewWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    ApngPreviewState* state = (ApngPreviewState*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);

    switch (msg) {
    case WM_CREATE: {
        CREATESTRUCTW* cs = (CREATESTRUCTW*)lp;
        state = (ApngPreviewState*)cs->lpCreateParams;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)state);

        if (state && state->frames.size() > 1) {
            UINT delay = state->frames[0].delayMs;
            SetTimer(hwnd, 1, delay, nullptr);
        }
        return 0;
    }

    case WM_TIMER: {
        if (wp == 1 && state && state->frames.size() > 1) {
            KillTimer(hwnd, 1);
            state->currentFrame = (state->currentFrame + 1) % state->frames.size();
            InvalidateRect(hwnd, nullptr, FALSE);

            UINT nextDelay = state->frames[state->currentFrame].delayMs;
            SetTimer(hwnd, 1, nextDelay, nullptr);
        }
        return 0;
    }

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        PaintApngState(hwnd, hdc, state);
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_PRINTCLIENT: {
        HDC hdc = (HDC)wp;
        PaintApngState(hwnd, hdc, state);
        return 0;
    }

    case WM_SIZE: {
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }

    case WM_DESTROY: {
        KillTimer(hwnd, 1);
        if (state) {
            delete state;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        }
        return 0;
    }
    }

    return DefWindowProcW(hwnd, msg, wp, lp);
}

static uint32_t CalculateCRC32(const uint8_t* data, size_t length) {
    static uint32_t table[256];
    static bool haveTable = false;
    if (!haveTable) {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) {
                c = (c & 1) ? (0xEDB88320L ^ (c >> 1)) : (c >> 1);
            }
            table[i] = c;
        }
        haveTable = true;
    }
    uint32_t c = 0xFFFFFFFFL;
    for (size_t i = 0; i < length; ++i) {
        c = table[(c ^ data[i]) & 0xFF] ^ (c >> 8);
    }
    return c ^ 0xFFFFFFFFL;
}

static uint32_t ReadBE32(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static uint16_t ReadBE16(const uint8_t* p) {
    return ((uint16_t)p[0] << 8) | (uint16_t)p[1];
}

static void WriteBE32(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

// The sizes come from the file: at most 100 million pixels a picture, and for the animation as much as fits in
// 512 MB and five seconds of reading. What was read by then still plays.
constexpr uint64_t MAX_PIXELS = 100000000, MAX_ANIMATION_PIXELS = 128ull << 20;
constexpr ULONGLONG MAX_READ_MS = 5000;

struct ParsedApngFrame {
    uint32_t width{0};
    uint32_t height{0};
    uint32_t x_offset{0};
    uint32_t y_offset{0};
    uint16_t delay_num{0};
    uint16_t delay_den{0};
    uint8_t dispose_op{0};
    uint8_t blend_op{0};
    std::vector<std::pair<const uint8_t*, size_t>> idat_chunks;
};

struct ParsedApng {
    uint32_t globalW{0};
    uint32_t globalH{0};
    std::vector<uint8_t> ihdr_tail; // 5 bytes: bit_depth, color_type, comp, filter, interlace
    std::vector<std::pair<std::vector<uint8_t>, std::vector<uint8_t>>> ancillary; // (4-byte type, data)
    std::vector<ParsedApngFrame> frames;
};

static bool ReadStreamToBytes(IStream* stream, std::vector<uint8_t>& out) {
    if (!stream) return false;
    LARGE_INTEGER zero{};
    stream->Seek(zero, STREAM_SEEK_SET, nullptr);
    STATSTG stat{};
    if (SUCCEEDED(stream->Stat(&stat, STATFLAG_NONAME)) && stat.cbSize.QuadPart > 0 &&
        stat.cbSize.QuadPart < 100 * 1024 * 1024) {
        out.resize((size_t)stat.cbSize.QuadPart);
        ULONG read = 0;
        return SUCCEEDED(stream->Read(out.data(), (ULONG)out.size(), &read)) && read == out.size();
    }
    out.clear();
    uint8_t buf[65536];
    ULONG read = 0;
    while (SUCCEEDED(stream->Read(buf, sizeof(buf), &read)) && read > 0) {
        out.insert(out.end(), buf, buf + read);
    }
    return !out.empty();
}

static bool ReadFileToBytes(const wchar_t* filePath, std::vector<uint8_t>& out) {
    HANDLE hFile =
        CreateFileW(filePath, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return false;
    DWORD size = GetFileSize(hFile, nullptr);
    if (size == 0 || size > 100 * 1024 * 1024) {
        CloseHandle(hFile);
        return false;
    }
    out.resize(size);
    DWORD read = 0;
    BOOL ok = ReadFile(hFile, out.data(), size, &read, nullptr) && read == size;
    CloseHandle(hFile);
    return ok;
}

static bool ParseApngBytes(const std::vector<uint8_t>& data, ParsedApng& apng) {
    if (data.size() < 8) return false;
    static const uint8_t PNG_SIG[8] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};
    if (memcmp(data.data(), PNG_SIG, 8) != 0) return false;

    size_t pos = 8;
    bool hasAcTL = false;
    ParsedApngFrame* curFrame = nullptr;
    std::vector<ParsedApngFrame> tempFrames;

    while (pos + 8 <= data.size()) {
        uint32_t length = ReadBE32(&data[pos]);
        uint32_t ctype = ReadBE32(&data[pos + 4]);
        const uint8_t* cdata = data.data() + pos + 8;
        if (pos + 8 + length + 4 > data.size()) break;
        pos += 8 + length + 4;

        if (ctype == 0x49484452) { // IHDR
            if (length < 13) return false;
            apng.globalW = ReadBE32(cdata);
            apng.globalH = ReadBE32(cdata + 4);
            apng.ihdr_tail.assign(cdata + 8, cdata + 13);
        } else if (ctype == 0x6163544C) { // acTL
            hasAcTL = true;
        } else if (ctype == 0x6663544C) { // fcTL
            if (length < 26) continue;
            ParsedApngFrame pf{};
            pf.width = ReadBE32(cdata + 4);
            pf.height = ReadBE32(cdata + 8);
            pf.x_offset = ReadBE32(cdata + 12);
            pf.y_offset = ReadBE32(cdata + 16);
            pf.delay_num = ReadBE16(cdata + 20);
            pf.delay_den = ReadBE16(cdata + 22);
            pf.dispose_op = cdata[24];
            pf.blend_op = cdata[25];
            tempFrames.push_back(pf);
            curFrame = &tempFrames.back();
        } else if (ctype == 0x49444154) { // IDAT
            if (curFrame) {
                curFrame->idat_chunks.push_back({cdata, length});
            } else {
                // Non-animated default frame
                ParsedApngFrame defFrame{};
                defFrame.width = apng.globalW;
                defFrame.height = apng.globalH;
                defFrame.idat_chunks.push_back({cdata, length});
                tempFrames.push_back(defFrame);
                curFrame = &tempFrames.back();
            }
        } else if (ctype == 0x66644154) { // fdAT
            if (curFrame && length > 4) {
                curFrame->idat_chunks.push_back({cdata + 4, length - 4});
            }
        } else if (ctype == 0x49454E44) { // IEND
            break;
        } else {
            // Ancillary chunk before IDAT (PLTE, tRNS, etc.)
            if (!curFrame) {
                std::vector<uint8_t> typeVec(4);
                WriteBE32(typeVec.data(), ctype);
                std::vector<uint8_t> dataVec(cdata, cdata + length);
                apng.ancillary.push_back({std::move(typeVec), std::move(dataVec)});
            }
        }
    }

    auto fits = [](uint32_t w, uint32_t h) { return w > 0 && h > 0 && (uint64_t)w * h <= MAX_PIXELS; };
    if (!fits(apng.globalW, apng.globalH) || apng.ihdr_tail.size() != 5 || tempFrames.empty()) return false;
    for (const auto& f : tempFrames)
        if (!fits(f.width, f.height)) return false;
    apng.frames = std::move(tempFrames);
    return true;
}

static std::vector<uint8_t> BuildSubPng(const ParsedApng& apng, const ParsedApngFrame& frame) {
    std::vector<uint8_t> out;
    static const uint8_t PNG_SIG[8] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};
    out.insert(out.end(), PNG_SIG, PNG_SIG + 8);

    // IHDR
    uint8_t ihdrBuf[17];
    WriteBE32(ihdrBuf, 0x49484452); // "IHDR"
    WriteBE32(ihdrBuf + 4, frame.width);
    WriteBE32(ihdrBuf + 8, frame.height);
    memcpy(ihdrBuf + 12, apng.ihdr_tail.data(), 5);

    uint8_t lenBuf[4];
    WriteBE32(lenBuf, 13);
    out.insert(out.end(), lenBuf, lenBuf + 4);
    out.insert(out.end(), ihdrBuf, ihdrBuf + 17);
    uint32_t ihdrCrc = CalculateCRC32(ihdrBuf, 17);
    WriteBE32(lenBuf, ihdrCrc);
    out.insert(out.end(), lenBuf, lenBuf + 4);

    // Ancillary chunks
    for (const auto& anc : apng.ancillary) {
        WriteBE32(lenBuf, (uint32_t)anc.second.size());
        out.insert(out.end(), lenBuf, lenBuf + 4);
        out.insert(out.end(), anc.first.begin(), anc.first.end());
        out.insert(out.end(), anc.second.begin(), anc.second.end());

        std::vector<uint8_t> crcBuf;
        crcBuf.insert(crcBuf.end(), anc.first.begin(), anc.first.end());
        crcBuf.insert(crcBuf.end(), anc.second.begin(), anc.second.end());
        uint32_t crc = CalculateCRC32(crcBuf.data(), crcBuf.size());
        WriteBE32(lenBuf, crc);
        out.insert(out.end(), lenBuf, lenBuf + 4);
    }

    // IDAT chunks
    for (const auto& chunk : frame.idat_chunks) {
        WriteBE32(lenBuf, (uint32_t)chunk.second);
        out.insert(out.end(), lenBuf, lenBuf + 4);
        static const uint8_t IDAT_TAG[4] = {'I', 'D', 'A', 'T'};
        out.insert(out.end(), IDAT_TAG, IDAT_TAG + 4);
        out.insert(out.end(), chunk.first, chunk.first + chunk.second);

        std::vector<uint8_t> crcBuf(4 + chunk.second);
        memcpy(crcBuf.data(), IDAT_TAG, 4);
        memcpy(crcBuf.data() + 4, chunk.first, chunk.second);
        uint32_t crc = CalculateCRC32(crcBuf.data(), crcBuf.size());
        WriteBE32(lenBuf, crc);
        out.insert(out.end(), lenBuf, lenBuf + 4);
    }

    // IEND
    static const uint8_t IEND_CHUNK[12] = {0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82};
    out.insert(out.end(), IEND_CHUNK, IEND_CHUNK + 12);

    return out;
}

static bool DecodeSubPngPixels(IWICImagingFactory* factory, const std::vector<uint8_t>& pngBytes, uint32_t reqW,
                               uint32_t reqH, std::vector<uint32_t>& outPixels) {
    if (!factory || pngBytes.empty() || reqW == 0 || reqH == 0) return false;

    ComPtr<IStream> stream;
    stream.Attach(SHCreateMemStream(pngBytes.data(), (UINT)pngBytes.size()));
    if (!stream) return false;

    ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder)))
        return false;

    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, &frame))) return false;

    ComPtr<IWICFormatConverter> conv;
    if (FAILED(factory->CreateFormatConverter(&conv))) return false;
    if (FAILED(conv->Initialize(frame.Get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0.0f,
                                WICBitmapPaletteTypeCustom)))
        return false;

    outPixels.resize((size_t)reqW * (size_t)reqH);
    return SUCCEEDED(conv->CopyPixels(nullptr, reqW * 4, reqW * 4 * reqH, (BYTE*)outPixels.data()));
}

static HBITMAP CreatePreviewFrameBitmap(const std::vector<uint32_t>& canvas, uint32_t w, uint32_t h) {
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = (LONG)w;
    bi.bmiHeader.biHeight = -(LONG)h; // top-down
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HDC screenDc = GetDC(nullptr);
    HBITMAP hBmp = CreateDIBSection(screenDc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screenDc);

    if (!hBmp || !bits) return nullptr;

    uint32_t* dst = (uint32_t*)bits;
    const size_t total = (size_t)w * (size_t)h;
    for (size_t i = 0; i < total; ++i) {
        uint32_t px = canvas[i];
        uint32_t a = (px >> 24) & 0xFF;
        if (a == 255) {
            dst[i] = px;
        } else if (a == 0) {
            dst[i] = 0xFF181818; // dark canvas background
        } else {
            uint32_t r = (px >> 16) & 0xFF;
            uint32_t g = (px >> 8) & 0xFF;
            uint32_t b = px & 0xFF;

            uint32_t outR = (r * a + 24 * (255 - a) + 127) / 255;
            uint32_t outG = (g * a + 24 * (255 - a) + 127) / 255;
            uint32_t outB = (b * a + 24 * (255 - a) + 127) / 255;

            dst[i] = 0xFF000000 | (outR << 16) | (outG << 8) | outB;
        }
    }

    return hBmp;
}

static HBITMAP CreateThumbnailBitmap(const std::vector<uint32_t>& canvas, uint32_t srcW, uint32_t srcH, UINT reqW,
                                     UINT reqH) {
    if (srcW == 0 || srcH == 0) return nullptr;

    UINT destW = srcW;
    UINT destH = srcH;
    if (reqW > 0 && reqH > 0) {
        float scale = (std::min)((float)reqW / srcW, (float)reqH / srcH);
        destW = (UINT)(std::max)(1, (int)(srcW * scale));
        destH = (UINT)(std::max)(1, (int)(srcH * scale));
    }

    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = (LONG)destW;
    bi.bmiHeader.biHeight = -(LONG)destH; // top-down
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HDC screenDc = GetDC(nullptr);
    HBITMAP hBmp = CreateDIBSection(screenDc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screenDc);

    if (!hBmp || !bits) return nullptr;

    if (destW == srcW && destH == srcH) {
        uint32_t* dst = (uint32_t*)bits;
        const size_t total = (size_t)srcW * (size_t)srcH;
        for (size_t i = 0; i < total; ++i) {
            uint32_t px = canvas[i];
            uint32_t a = (px >> 24) & 0xFF;
            if (a == 0) {
                dst[i] = 0xFFFFFFFF; // white background for transparent thumbnail
            } else if (a == 255) {
                dst[i] = px;
            } else {
                uint32_t r = (px >> 16) & 0xFF;
                uint32_t g = (px >> 8) & 0xFF;
                uint32_t b = px & 0xFF;
                uint32_t outR = (r * a + 255 * (255 - a) + 127) / 255;
                uint32_t outG = (g * a + 255 * (255 - a) + 127) / 255;
                uint32_t outB = (b * a + 255 * (255 - a) + 127) / 255;
                dst[i] = 0xFF000000 | (outR << 16) | (outG << 8) | outB;
            }
        }
        return hBmp;
    }

    // High quality box/bilinear downsample
    uint32_t* dst = (uint32_t*)bits;
    for (UINT dy = 0; dy < destH; ++dy) {
        float sy = ((float)dy + 0.5f) * ((float)srcH / (float)destH) - 0.5f;
        int iy = (int)sy;
        if (iy < 0) iy = 0;
        if (iy >= (int)srcH - 1) iy = (int)srcH - 1;

        for (UINT dx = 0; dx < destW; ++dx) {
            float sx = ((float)dx + 0.5f) * ((float)srcW / (float)destW) - 0.5f;
            int ix = (int)sx;
            if (ix < 0) ix = 0;
            if (ix >= (int)srcW - 1) ix = (int)srcW - 1;

            uint32_t px = canvas[(size_t)iy * srcW + ix];
            uint32_t a = (px >> 24) & 0xFF;
            if (a == 0) {
                dst[(size_t)dy * destW + dx] = 0xFFFFFFFF;
            } else if (a == 255) {
                dst[(size_t)dy * destW + dx] = px;
            } else {
                uint32_t r = (px >> 16) & 0xFF;
                uint32_t g = (px >> 8) & 0xFF;
                uint32_t b = px & 0xFF;
                uint32_t outR = (r * a + 255 * (255 - a) + 127) / 255;
                uint32_t outG = (g * a + 255 * (255 - a) + 127) / 255;
                uint32_t outB = (b * a + 255 * (255 - a) + 127) / 255;
                dst[(size_t)dy * destW + dx] = 0xFF000000 | (outR << 16) | (outG << 8) | outB;
            }
        }
    }

    return hBmp;
}

} // namespace

HRESULT RenderApngStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!stream || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;

    std::vector<uint8_t> bytes;
    if (!ReadStreamToBytes(stream, bytes)) return E_FAIL;

    ParsedApng apng;
    if (!ParseApngBytes(bytes, apng)) return E_FAIL;

    ComPtr<IWICImagingFactory> factory;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
    if (FAILED(hr)) return hr;

    const auto& f0 = apng.frames[0];
    auto subPng = BuildSubPng(apng, f0);
    std::vector<uint32_t> subPixels;
    if (!DecodeSubPngPixels(factory.Get(), subPng, f0.width, f0.height, subPixels)) return E_FAIL;

    std::vector<uint32_t> canvas((size_t)apng.globalW * (size_t)apng.globalH, 0x00000000);
    for (uint32_t py = 0; py < f0.height; ++py) {
        uint32_t cy = f0.y_offset + py;
        if (cy >= apng.globalH) break;
        for (uint32_t px = 0; px < f0.width; ++px) {
            uint32_t cx = f0.x_offset + px;
            if (cx >= apng.globalW) break;
            canvas[(size_t)cy * apng.globalW + cx] = subPixels[(size_t)py * f0.width + px];
        }
    }

    HBITMAP hBmp = CreateThumbnailBitmap(canvas, apng.globalW, apng.globalH, width, height);
    if (!hBmp) return E_FAIL;

    *outBitmap = hBmp;
    return S_OK;
}

HRESULT RenderApngToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!filePath || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;

    std::vector<uint8_t> bytes;
    if (!ReadFileToBytes(filePath, bytes)) return E_FAIL;

    ComPtr<IStream> stream;
    stream.Attach(SHCreateMemStream(bytes.data(), (UINT)bytes.size()));
    if (!stream) return E_FAIL;

    return RenderApngStreamToBitmap(stream.Get(), width, height, outBitmap);
}

HRESULT RenderApngToWindow(const wchar_t* filePath, IStream* stream, HWND hwnd) {
    if (!hwnd) return E_INVALIDARG;

    std::vector<uint8_t> bytes;
    if (stream) {
        if (!ReadStreamToBytes(stream, bytes)) return E_FAIL;
    } else if (filePath && *filePath) {
        if (!ReadFileToBytes(filePath, bytes)) return E_FAIL;
    } else {
        return E_INVALIDARG;
    }

    ParsedApng apng;
    if (!ParseApngBytes(bytes, apng)) return E_FAIL;

    ComPtr<IWICImagingFactory> factory;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
    if (FAILED(hr)) return hr;

    RECT rc;
    GetClientRect(hwnd, &rc);
    int previewW = rc.right - rc.left;
    int previewH = rc.bottom - rc.top;

    auto state = std::make_unique<ApngPreviewState>();
    std::vector<uint32_t> canvas((size_t)apng.globalW * (size_t)apng.globalH, 0x00000000);
    std::vector<uint32_t> prevCanvas;

    uint32_t prevX = 0, prevY = 0, prevW = 0, prevH = 0;
    uint8_t prevDisp = 0;

    const ULONGLONG started = GetTickCount64();
    const uint64_t canvasPixels = (uint64_t)apng.globalW * apng.globalH;
    for (size_t i = 0; i < apng.frames.size(); ++i) {
        if (i > 0 && ((i + 1) * canvasPixels > MAX_ANIMATION_PIXELS || GetTickCount64() - started > MAX_READ_MS)) break;
        const auto& f = apng.frames[i];

        // 1. Dispose previous frame
        if (i > 0) {
            if (prevDisp == 1) { // BACKGROUND
                for (uint32_t py = 0; py < prevH; ++py) {
                    uint32_t cy = prevY + py;
                    if (cy >= apng.globalH) break;
                    for (uint32_t px = 0; px < prevW; ++px) {
                        uint32_t cx = prevX + px;
                        if (cx >= apng.globalW) break;
                        canvas[(size_t)cy * apng.globalW + cx] = 0x00000000;
                    }
                }
            } else if (prevDisp == 2) { // PREVIOUS
                canvas = prevCanvas;
            }
        }

        // 2. If current frame requests restore-to-previous, save current canvas
        if (f.dispose_op == 2) {
            prevCanvas = canvas;
        }

        // 3. Decode sub-PNG for this frame
        auto subPng = BuildSubPng(apng, f);
        std::vector<uint32_t> subPixels;
        if (!DecodeSubPngPixels(factory.Get(), subPng, f.width, f.height, subPixels)) continue;

        // 4. Blend onto canvas
        for (uint32_t py = 0; py < f.height; ++py) {
            uint32_t cy = f.y_offset + py;
            if (cy >= apng.globalH) break;
            for (uint32_t px = 0; px < f.width; ++px) {
                uint32_t cx = f.x_offset + px;
                if (cx >= apng.globalW) break;

                uint32_t src = subPixels[(size_t)py * f.width + px];
                size_t cidx = (size_t)cy * apng.globalW + cx;

                if (f.blend_op == 0) { // SOURCE
                    canvas[cidx] = src;
                } else { // OVER
                    uint32_t sa = (src >> 24) & 0xFF;
                    if (sa == 255) {
                        canvas[cidx] = src;
                    } else if (sa > 0) {
                        uint32_t dst = canvas[cidx];
                        uint32_t da = (dst >> 24) & 0xFF;
                        uint32_t sr = (src >> 16) & 0xFF;
                        uint32_t sg = (src >> 8) & 0xFF;
                        uint32_t sb = src & 0xFF;
                        uint32_t dr = (dst >> 16) & 0xFF;
                        uint32_t dg = (dst >> 8) & 0xFF;
                        uint32_t db = dst & 0xFF;

                        uint32_t a_out = sa + (da * (255 - sa) + 127) / 255;
                        if (a_out > 0) {
                            uint32_t r_out = (sr * sa + dr * da * (255 - sa) / 255 + (a_out / 2)) / a_out;
                            uint32_t g_out = (sg * sa + dg * da * (255 - sa) / 255 + (a_out / 2)) / a_out;
                            uint32_t b_out = (sb * sa + db * da * (255 - sa) / 255 + (a_out / 2)) / a_out;
                            canvas[cidx] = (a_out << 24) | (r_out << 16) | (g_out << 8) | b_out;
                        }
                    }
                }
            }
        }

        prevX = f.x_offset;
        prevY = f.y_offset;
        prevW = f.width;
        prevH = f.height;
        prevDisp = f.dispose_op;

        UINT delayMs = 100;
        if (f.delay_den != 0) {
            delayMs = ((UINT)f.delay_num * 1000) / (UINT)f.delay_den;
        } else if (f.delay_num != 0) {
            delayMs = (UINT)f.delay_num * 10;
        }
        if (delayMs <= 10) delayMs = 100;

        HBITMAP hBmp = CreatePreviewFrameBitmap(canvas, apng.globalW, apng.globalH);
        if (hBmp) {
            ApngFrame af{};
            af.hBitmap = hBmp;
            af.width = (int)apng.globalW;
            af.height = (int)apng.globalH;
            af.delayMs = delayMs;
            state->frames.push_back(af);
        }
    }

    if (state->frames.empty()) return E_FAIL;

    HINSTANCE hInst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = ApngPreviewWndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = APNG_PREVIEW_WINDOW_CLASS;
    RegisterClassExW(&wc);

    HWND child =
        CreateWindowExW(0, APNG_PREVIEW_WINDOW_CLASS, L"", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 0,
                        0, previewW, previewH, hwnd, nullptr, hInst, state.get());

    if (!child) return HRESULT_FROM_WIN32(GetLastError());

    state.release(); // Ownership transferred to window GWLP_USERDATA
    return S_OK;
}
