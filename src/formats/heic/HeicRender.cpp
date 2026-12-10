// SPDX-License-Identifier: MIT
// HeicRender.cpp: ShellThumbs thumbnail and preview renderer for heic formats.
#include "HeicRender.h"
#include "../../common/ZipExtractor.h"
#include <string>
#include <vector>
#include <algorithm>

namespace {

inline uint32_t ReadBe32(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

HRESULT RenderHeicCard(const uint8_t* data, size_t size, UINT reqW, UINT reqH, HBITMAP* outBitmap) {
    uint32_t origW = 0, origH = 0;

    // Search for 'ispe' box in HEIF metadata
    if (data && size >= 16) {
        for (size_t i = 0; i + 16 <= size; ++i) {
            if (data[i] == 'i' && data[i + 1] == 's' && data[i + 2] == 'p' && data[i + 3] == 'e') {
                origW = ReadBe32(data + i + 8);
                origH = ReadBe32(data + i + 12);
                if (origW > 0 && origH > 0 && origW <= 65536 && origH <= 65536) {
                    break;
                }
            }
        }
    }

    UINT w = (reqW > 0) ? reqW : 512;
    UINT h = (reqH > 0) ? reqH : 512;
    if (w < 128) w = 128;
    if (h < 128) h = 128;

    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = (LONG)w;
    bi.bmiHeader.biHeight = -(LONG)h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HDC screenDC = GetDC(nullptr);
    HBITMAP hBmp = CreateDIBSection(screenDC, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screenDC);
    if (!hBmp || !bits) return E_FAIL;

    HDC memDC = CreateCompatibleDC(nullptr);
    HGDIOBJ old = SelectObject(memDC, hBmp);

    // Dark background: RGB(26, 29, 32)
    RECT rc{0, 0, (LONG)w, (LONG)h};
    HBRUSH bgBrush = CreateSolidBrush(RGB(26, 29, 32));
    FillRect(memDC, &rc, bgBrush);
    DeleteObject(bgBrush);

    // Draw Modern Photo / Camera Card
    HPEN cardPen = CreatePen(PS_SOLID, 2, RGB(0, 164, 228));
    HGDIOBJ oldPen = SelectObject(memDC, cardPen);

    float cx = w * 0.5f;
    float cy = h * 0.40f;
    float cardW = (std::min)(w, h) * 0.38f;
    float cardH = cardW * 0.65f;

    // Rounded rectangle / Camera body
    HBRUSH frameBrush = CreateSolidBrush(RGB(38, 42, 48));
    HGDIOBJ oldBrush = SelectObject(memDC, frameBrush);
    RoundRect(memDC, (int)(cx - cardW), (int)(cy - cardH), (int)(cx + cardW), (int)(cy + cardH), 16, 16);

    // Lens circle
    HPEN lensPen = CreatePen(PS_SOLID, 2, RGB(255, 255, 255));
    SelectObject(memDC, lensPen);
    HBRUSH lensBrush = CreateSolidBrush(RGB(20, 24, 28));
    SelectObject(memDC, lensBrush);
    float lensR = cardH * 0.55f;
    Ellipse(memDC, (int)(cx - lensR), (int)(cy - lensR), (int)(cx + lensR), (int)(cy + lensR));

    DeleteObject(lensBrush);
    DeleteObject(lensPen);
    SelectObject(memDC, oldBrush);
    DeleteObject(frameBrush);

    // Typography
    SetBkMode(memDC, TRANSPARENT);
    SetTextColor(memDC, RGB(255, 255, 255));

    int titleFontSize = (std::max)(12, (int)(h * 0.058f));
    HFONT hTitleFont =
        CreateFontW(titleFontSize, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                    CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    HGDIOBJ oldFont = SelectObject(memDC, hTitleFont);

    std::wstring title = L"High Efficiency Image (.heic)";
    if (origW > 0 && origH > 0) {
        title = std::to_wstring(origW) + L" \xD7 " + std::to_wstring(origH);
    }
    RECT rTitle{(LONG)(w * 0.05f), (LONG)(cy + cardH + h * 0.08f), (LONG)(w * 0.95f), (LONG)(h * 0.88f)};
    DrawTextW(memDC, title.c_str(), -1, &rTitle, DT_CENTER | DT_SINGLELINE | DT_NOPREFIX);

    if (h >= 180) {
        int subFontSize = (std::max)(10, (int)(h * 0.038f));
        HFONT hSubFont =
            CreateFontW(subFontSize, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                        CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
        SelectObject(memDC, hSubFont);
        SetTextColor(memDC, RGB(160, 170, 180));

        std::wstring detail = L"HEIF / HEVC High Efficiency Image";
        RECT rDetail{(LONG)(w * 0.05f), (LONG)(cy + cardH + h * 0.09f + titleFontSize + 4), (LONG)(w * 0.95f),
                     (LONG)(h * 0.96f)};
        DrawTextW(memDC, detail.c_str(), -1, &rDetail, DT_CENTER | DT_WORDBREAK | DT_NOPREFIX);

        DeleteObject(hSubFont);
    }

    SelectObject(memDC, oldFont);
    DeleteObject(hTitleFont);
    SelectObject(memDC, oldPen);
    DeleteObject(cardPen);
    SelectObject(memDC, old);
    DeleteDC(memDC);

    // Ensure alpha channel is 0xFF (opaque) so Explorer does not treat GDI zeros as transparent
    if (bits) {
        uint32_t* p = (uint32_t*)bits;
        for (size_t i = 0; i < (size_t)w * h; ++i) {
            p[i] |= 0xFF000000;
        }
    }

    *outBitmap = hBmp;
    return S_OK;
}

} // namespace

HRESULT RenderHeicStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!stream || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;
    std::vector<uint8_t> buf;
    if (!ShellThumbs::ReadSourceBytes(nullptr, stream, buf)) return E_FAIL;

    if (SUCCEEDED(ShellThumbs::DecodeWicImage(buf.data(), buf.size(), width, height, outBitmap)) && *outBitmap) {
        return S_OK;
    }
    return RenderHeicCard(buf.data(), buf.size(), width, height, outBitmap);
}

HRESULT RenderHeicToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!filePath || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;
    std::vector<uint8_t> buf;
    if (!ShellThumbs::ReadSourceBytes(filePath, nullptr, buf)) return E_FAIL;

    if (SUCCEEDED(ShellThumbs::DecodeWicImage(buf.data(), buf.size(), width, height, outBitmap)) && *outBitmap) {
        return S_OK;
    }
    return RenderHeicCard(buf.data(), buf.size(), width, height, outBitmap);
}

HRESULT RenderHeicStreamToWindow(IStream* stream, HWND hwnd) {
    if (!stream || !IsWindow(hwnd)) return E_INVALIDARG;
    RECT rc{};
    GetClientRect(hwnd, &rc);
    int width = rc.right - rc.left;
    int height = rc.bottom - rc.top;
    if (width <= 0 || height <= 0) return S_OK;

    HBITMAP bitmap = nullptr;
    HRESULT hr = RenderHeicStreamToBitmap(stream, (UINT)width, (UINT)height, &bitmap);
    if (FAILED(hr) || !bitmap) return hr;

    hr = ShellThumbs::RenderBitmapToWindow(bitmap, hwnd);
    DeleteObject(bitmap);
    return hr;
}

HRESULT RenderHeicToWindow(const wchar_t* filePath, HWND hwnd) {
    if (!filePath || !IsWindow(hwnd)) return E_INVALIDARG;
    Microsoft::WRL::ComPtr<IStream> stream;
    HRESULT hr = SHCreateStreamOnFileEx(filePath, STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL, FALSE,
                                        nullptr, &stream);
    if (FAILED(hr)) return hr;
    return RenderHeicStreamToWindow(stream.Get(), hwnd);
}
