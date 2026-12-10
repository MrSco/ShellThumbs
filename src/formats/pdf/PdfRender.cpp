// SPDX-License-Identifier: MIT
// PdfRender.cpp: ShellThumbs thumbnail and preview renderer for pdf formats.
#define _SILENCE_EXPERIMENTAL_COROUTINE_DEPRECATION_WARNINGS 1
#include <coroutine>
#include "PdfRender.h"
#include <vector>
#include <algorithm>
#include <string>
#include <future>
#include <wrl/client.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Storage.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/Windows.Data.Pdf.h>
#include <windows.data.pdf.interop.h>
#include <d3d11.h>
#include <d2d1_1.h>
#include <shcore.h>
#include <shlwapi.h>
#include <uxtheme.h>
#include <dwmapi.h>

#pragma comment(lib, "windowsapp.lib")
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "shcore.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "uxtheme.lib")
#pragma comment(lib, "dwmapi.lib")

using Microsoft::WRL::ComPtr;

namespace {

static const wchar_t* PDF_PREVIEW_WINDOW_CLASS = L"ShellThumbsPdfPreviewWindowClass";

static bool ShouldUseDarkMode() {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", 0,
                      KEY_READ, &hKey) == ERROR_SUCCESS) {
        DWORD val = 1;
        DWORD cb = sizeof(val);
        if (RegQueryValueExW(hKey, L"AppsUseLightTheme", nullptr, nullptr, (LPBYTE)&val, &cb) == ERROR_SUCCESS) {
            RegCloseKey(hKey);
            return val == 0;
        }
        RegCloseKey(hKey);
    }
    return false;
}

static void ApplyThemeToWindow(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) return;
    static bool s_inApply = false;
    if (s_inApply) return;
    s_inApply = true;

    bool isDark = ShouldUseDarkMode();

    HMODULE hUxTheme = GetModuleHandleW(L"uxtheme.dll");
    if (!hUxTheme) hUxTheme = LoadLibraryW(L"uxtheme.dll");
    if (hUxTheme) {
        // Ordinal 135: SetPreferredAppMode (1903+)
        typedef INT(WINAPI * fnSetPreferredAppMode)(INT);
        auto pSetMode = (fnSetPreferredAppMode)GetProcAddress(hUxTheme, MAKEINTRESOURCEA(135));
        if (pSetMode) pSetMode(isDark ? 2 /* AllowDark */ : 0 /* Default */);

        // Ordinal 133 / 135: AllowDarkModeForWindow
        typedef BOOL(WINAPI * fnAllowDarkModeForWindow)(HWND, BOOL);
        auto pAllow = (fnAllowDarkModeForWindow)GetProcAddress(hUxTheme, MAKEINTRESOURCEA(133));
        if (pAllow) pAllow(hwnd, isDark);
    }

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
    BOOL darkVal = isDark ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &darkVal, sizeof(darkVal));

    SetWindowTheme(hwnd, isDark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
    s_inApply = false;
}

struct PdfPageState {
    float origW{612.0f};
    float origH{792.0f};
    int drawW{0};
    int drawH{0};
    int yOffset{0};
    HBITMAP cachedBmp{nullptr};
};

struct PdfPreviewState {
    std::wstring filePath;
    std::vector<uint8_t> fileBuffer;
    winrt::Windows::Data::Pdf::PdfDocument doc{nullptr};
    uint32_t pageCount{0};
    std::vector<PdfPageState> pages;
    int totalHeight{0};
    int scrollY{0};
    int lastClientW{0};
    HBRUSH bgBrush{nullptr};
    bool isDarkMode{false};

    PdfPreviewState() {
        isDarkMode = ShouldUseDarkMode();
        bgBrush = CreateSolidBrush(isDarkMode ? RGB(32, 32, 32) : RGB(243, 243, 243));
    }

    ~PdfPreviewState() {
        ClearBitmaps();
        if (bgBrush) {
            DeleteObject(bgBrush);
            bgBrush = nullptr;
        }
    }

    void ClearBitmaps() {
        for (auto& p : pages) {
            if (p.cachedBmp) {
                DeleteObject(p.cachedBmp);
                p.cachedBmp = nullptr;
            }
        }
    }
};

static winrt::Windows::Data::Pdf::PdfDocument LoadDocMTA(const std::wstring& path, const std::vector<uint8_t>& buf) {
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    if (!buf.empty()) {
        IStream* memStream = SHCreateMemStream(buf.data(), (UINT)buf.size());
        if (memStream) {
            winrt::Windows::Storage::Streams::IRandomAccessStream winrtRas{nullptr};
            CreateRandomAccessStreamOverStream(memStream, BSOS_DEFAULT,
                                               winrt::guid_of<winrt::Windows::Storage::Streams::IRandomAccessStream>(),
                                               winrt::put_abi(winrtRas));
            memStream->Release();
            if (winrtRas) {
                try {
                    return winrt::Windows::Data::Pdf::PdfDocument::LoadFromStreamAsync(winrtRas).get();
                } catch (...) {
                }
            }
        }
    }
    if (!path.empty()) {
        IStream* fileStream = nullptr;
        if (SUCCEEDED(SHCreateStreamOnFileEx(path.c_str(), STGM_READ | STGM_SHARE_DENY_NONE, 0, FALSE, nullptr,
                                             &fileStream))) {
            winrt::Windows::Storage::Streams::IRandomAccessStream winrtRas{nullptr};
            CreateRandomAccessStreamOverStream(fileStream, BSOS_DEFAULT,
                                               winrt::guid_of<winrt::Windows::Storage::Streams::IRandomAccessStream>(),
                                               winrt::put_abi(winrtRas));
            fileStream->Release();
            if (winrtRas) {
                try {
                    return winrt::Windows::Data::Pdf::PdfDocument::LoadFromStreamAsync(winrtRas).get();
                } catch (...) {
                }
            }
        }
        try {
            auto storageFile = winrt::Windows::Storage::StorageFile::GetFileFromPathAsync(path).get();
            return winrt::Windows::Data::Pdf::PdfDocument::LoadFromFileAsync(storageFile).get();
        } catch (...) {
        }
    }
    return nullptr;
}

static HRESULT RenderPdfPageToHBitmap(winrt::Windows::Data::Pdf::PdfPage const& page, UINT dw, UINT dh,
                                      HBITMAP* outBitmap) {
    if (!outBitmap) return E_POINTER;
    *outBitmap = nullptr;
    if (dw == 0 || dh == 0) return E_INVALIDARG;

    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    D3D_FEATURE_LEVEL featureLevels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};
    ComPtr<ID3D11Device> d3dDevice;
    ComPtr<ID3D11DeviceContext> d3dContext;
    D3D_FEATURE_LEVEL fl;
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, featureLevels, 3,
                                   D3D11_SDK_VERSION, &d3dDevice, &fl, &d3dContext);
    if (FAILED(hr)) {
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags, featureLevels, 3, D3D11_SDK_VERSION,
                               &d3dDevice, &fl, &d3dContext);
    }
    if (FAILED(hr)) return hr;

    ComPtr<IDXGIDevice> dxgiDevice;
    hr = d3dDevice.As(&dxgiDevice);
    if (FAILED(hr)) return hr;

    HMODULE hPdfDll = LoadLibraryW(L"windows.data.pdf.dll");
    if (!hPdfDll) return HRESULT_FROM_WIN32(GetLastError());
    auto pfnPdfCreateRenderer = (PFN_PDF_CREATE_RENDERER)GetProcAddress(hPdfDll, "PdfCreateRenderer");
    if (!pfnPdfCreateRenderer) return E_FAIL;

    ComPtr<IPdfRendererNative> pdfRenderer;
    hr = pfnPdfCreateRenderer(dxgiDevice.Get(), &pdfRenderer);
    if (FAILED(hr)) return hr;

    D3D11_TEXTURE2D_DESC texDesc = {};
    texDesc.Width = dw;
    texDesc.Height = dh;
    texDesc.MipLevels = 1;
    texDesc.ArraySize = 1;
    texDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    texDesc.SampleDesc.Count = 1;
    texDesc.Usage = D3D11_USAGE_DEFAULT;
    texDesc.BindFlags = D3D11_BIND_RENDER_TARGET;

    ComPtr<ID3D11Texture2D> texture;
    hr = d3dDevice->CreateTexture2D(&texDesc, nullptr, &texture);
    if (FAILED(hr)) return hr;

    ComPtr<IDXGISurface> dxgiSurface;
    hr = texture.As(&dxgiSurface);
    if (FAILED(hr)) return hr;

    PDF_RENDER_PARAMS params = {};
    params.DestinationWidth = dw;
    params.DestinationHeight = dh;
    params.BackgroundColor = D2D1::ColorF(D2D1::ColorF::White);
    params.IgnoreHighContrast = TRUE;

    POINT offset = {0, 0};
    hr = pdfRenderer->RenderPageToSurface(winrt::get_unknown(page), dxgiSurface.Get(), offset, &params);
    if (FAILED(hr)) return hr;

    D3D11_TEXTURE2D_DESC stagingDesc = texDesc;
    stagingDesc.Usage = D3D11_USAGE_STAGING;
    stagingDesc.BindFlags = 0;
    stagingDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;

    ComPtr<ID3D11Texture2D> stagingTexture;
    hr = d3dDevice->CreateTexture2D(&stagingDesc, nullptr, &stagingTexture);
    if (FAILED(hr)) return hr;

    d3dContext->CopyResource(stagingTexture.Get(), texture.Get());

    D3D11_MAPPED_SUBRESOURCE mapped;
    hr = d3dContext->Map(stagingTexture.Get(), 0, D3D11_MAP_READ, 0, &mapped);
    if (FAILED(hr)) return hr;

    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = dw;
    bmi.bmiHeader.biHeight = -(LONG)dh; // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* pBits = nullptr;
    HBITMAP hbmp = CreateDIBSection(nullptr, &bmi, DIB_RGB_COLORS, &pBits, nullptr, 0);
    if (hbmp && pBits) {
        for (UINT y = 0; y < dh; ++y) {
            memcpy((BYTE*)pBits + y * dw * 4, (const BYTE*)mapped.pData + y * mapped.RowPitch, dw * 4);
        }
        *outBitmap = hbmp;
        hr = S_OK;
    } else {
        hr = E_OUTOFMEMORY;
    }

    d3dContext->Unmap(stagingTexture.Get(), 0);
    return hr;
}

static void UpdateLayout(HWND hwnd, PdfPreviewState* state) {
    if (!state || state->pages.empty()) return;
    RECT rc;
    GetClientRect(hwnd, &rc);
    int clientW = rc.right - rc.left;
    int clientH = rc.bottom - rc.top;
    if (clientW <= 0 || clientH <= 0) return;

    if (std::abs(clientW - state->lastClientW) > 16) {
        state->ClearBitmaps();
        state->lastClientW = clientW;
    }

    const int PAGE_MARGIN = 16;
    const int PAGE_GAP = 16;
    int availW = clientW - PAGE_MARGIN * 2;
    if (availW < 64) availW = 64;

    int currentY = PAGE_GAP;
    for (size_t i = 0; i < state->pages.size(); ++i) {
        auto& p = state->pages[i];
        p.drawW = availW;
        p.drawH = (int)(availW * (p.origH / (p.origW > 0.0f ? p.origW : 1.0f)));
        p.yOffset = currentY;
        currentY += p.drawH + PAGE_GAP;
    }
    state->totalHeight = currentY;

    if (state->totalHeight > clientH) {
        SCROLLINFO si{sizeof(si)};
        si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
        si.nMin = 0;
        si.nMax = state->totalHeight - 1;
        si.nPage = (UINT)clientH;
        state->scrollY = (std::clamp)(state->scrollY, 0, state->totalHeight - clientH);
        si.nPos = state->scrollY;
        SetScrollInfo(hwnd, SB_VERT, &si, TRUE);
        ShowScrollBar(hwnd, SB_VERT, TRUE);
    } else {
        state->scrollY = 0;
        SCROLLINFO si{sizeof(si)};
        si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
        si.nMin = 0;
        si.nMax = 0;
        si.nPage = 0;
        si.nPos = 0;
        SetScrollInfo(hwnd, SB_VERT, &si, TRUE);
        ShowScrollBar(hwnd, SB_VERT, FALSE);
    }
}

static LRESULT CALLBACK PdfWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    PdfPreviewState* state = (PdfPreviewState*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);

    switch (msg) {
    case WM_ERASEBKGND:
        return 1;

    case WM_SIZE: {
        if (state) {
            UpdateLayout(hwnd, state);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }

    case WM_VSCROLL: {
        if (!state) return 0;
        RECT rc;
        GetClientRect(hwnd, &rc);
        int clientH = rc.bottom - rc.top;
        int maxScroll = (std::max)(0, state->totalHeight - clientH);

        switch (LOWORD(wp)) {
        case SB_LINEUP:
            state->scrollY -= 40;
            break;
        case SB_LINEDOWN:
            state->scrollY += 40;
            break;
        case SB_PAGEUP:
            state->scrollY -= clientH;
            break;
        case SB_PAGEDOWN:
            state->scrollY += clientH;
            break;
        case SB_THUMBTRACK:
        case SB_THUMBPOSITION: {
            SCROLLINFO si{sizeof(si), SIF_TRACKPOS};
            GetScrollInfo(hwnd, SB_VERT, &si);
            state->scrollY = si.nTrackPos;
            break;
        }
        }
        state->scrollY = (std::clamp)(state->scrollY, 0, maxScroll);
        SetScrollPos(hwnd, SB_VERT, state->scrollY, TRUE);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }

    case WM_MOUSEWHEEL: {
        if (!state) return 0;
        RECT rc;
        GetClientRect(hwnd, &rc);
        int clientH = rc.bottom - rc.top;
        int maxScroll = (std::max)(0, state->totalHeight - clientH);
        short delta = GET_WHEEL_DELTA_WPARAM(wp);
        state->scrollY -= (delta / WHEEL_DELTA) * 60;
        state->scrollY = (std::clamp)(state->scrollY, 0, maxScroll);
        SetScrollPos(hwnd, SB_VERT, state->scrollY, TRUE);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }

    case WM_KEYDOWN: {
        if (!state) return 0;
        RECT rc;
        GetClientRect(hwnd, &rc);
        int clientH = rc.bottom - rc.top;
        int maxScroll = (std::max)(0, state->totalHeight - clientH);
        switch (wp) {
        case VK_UP:
            state->scrollY -= 40;
            break;
        case VK_DOWN:
            state->scrollY += 40;
            break;
        case VK_PRIOR:
            state->scrollY -= clientH;
            break;
        case VK_NEXT:
            state->scrollY += clientH;
            break;
        case VK_HOME:
            state->scrollY = 0;
            break;
        case VK_END:
            state->scrollY = maxScroll;
            break;
        default:
            return DefWindowProcW(hwnd, msg, wp, lp);
        }
        state->scrollY = (std::clamp)(state->scrollY, 0, maxScroll);
        SetScrollPos(hwnd, SB_VERT, state->scrollY, TRUE);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }

    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        if (!state) {
            EndPaint(hwnd, &ps);
            return 0;
        }

        RECT rc;
        GetClientRect(hwnd, &rc);
        int clientW = rc.right - rc.left;
        int clientH = rc.bottom - rc.top;
        if (clientW <= 0 || clientH <= 0) {
            EndPaint(hwnd, &ps);
            return 0;
        }

        HDC memDC = CreateCompatibleDC(hdc);
        HBITMAP memBmp = CreateCompatibleBitmap(hdc, clientW, clientH);
        HGDIOBJ oldBmp = SelectObject(memDC, memBmp);

        FillRect(memDC, &rc, state->bgBrush);

        int viewTop = state->scrollY;
        int viewBottom = viewTop + clientH;

        for (size_t i = 0; i < state->pages.size(); ++i) {
            auto& p = state->pages[i];
            int pageTop = p.yOffset;
            int pageBottom = pageTop + p.drawH;

            // Check if page intersects visible range
            if (pageBottom < viewTop || pageTop > viewBottom) continue;

            int screenY = pageTop - viewTop;
            int screenX = (clientW - p.drawW) / 2;
            if (screenX < 8) screenX = 8;

            if (!p.cachedBmp && state->doc) {
                try {
                    auto pdfPage = state->doc.GetPage((uint32_t)i);
                    RenderPdfPageToHBitmap(pdfPage, (UINT)p.drawW, (UINT)p.drawH, &p.cachedBmp);
                } catch (...) {
                }
            }

            if (p.cachedBmp) {
                HDC bmpDC = CreateCompatibleDC(hdc);
                HGDIOBJ oldPageBmp = SelectObject(bmpDC, p.cachedBmp);
                BitBlt(memDC, screenX, screenY, p.drawW, p.drawH, bmpDC, 0, 0, SRCCOPY);
                SelectObject(bmpDC, oldPageBmp);
                DeleteDC(bmpDC);
            }

            // Draw subtle page boundary
            COLORREF borderColor = (state && state->isDarkMode) ? RGB(55, 55, 55) : RGB(210, 210, 210);
            HPEN borderPen = CreatePen(PS_SOLID, 1, borderColor);
            HGDIOBJ oldPen = SelectObject(memDC, borderPen);
            HGDIOBJ oldBrush = SelectObject(memDC, GetStockObject(NULL_BRUSH));
            Rectangle(memDC, screenX - 1, screenY - 1, screenX + p.drawW + 1, screenY + p.drawH + 1);
            SelectObject(memDC, oldBrush);
            SelectObject(memDC, oldPen);
            DeleteObject(borderPen);
        }

        BitBlt(hdc, 0, 0, clientW, clientH, memDC, 0, 0, SRCCOPY);

        SelectObject(memDC, oldBmp);
        DeleteObject(memBmp);
        DeleteDC(memDC);

        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_THEMECHANGED:
    case WM_SETTINGCHANGE: {
        if (state) {
            state->isDarkMode = ShouldUseDarkMode();
            if (state->bgBrush) DeleteObject(state->bgBrush);
            state->bgBrush = CreateSolidBrush(state->isDarkMode ? RGB(32, 32, 32) : RGB(243, 243, 243));
            InvalidateRect(hwnd, nullptr, TRUE);
        }
        return 0;
    }

    case WM_NCDESTROY: {
        if (state) {
            delete state;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        }
        return 0;
    }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace

HRESULT RenderPdfToBitmap(LPCWSTR filePath, IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!outBitmap) return E_POINTER;
    *outBitmap = nullptr;
    if (width == 0) width = 256;
    if (height == 0) height = 256;

    std::wstring pathStr = (filePath && *filePath) ? filePath : L"";
    std::vector<uint8_t> streamBuffer;
    if (pathStr.empty() && stream) {
        STATSTG stat{};
        if (SUCCEEDED(stream->Stat(&stat, STATFLAG_NONAME)) && stat.cbSize.QuadPart > 0) {
            constexpr ULONGLONG kMaxPdfBytes = 256ULL * 1024ULL * 1024ULL;
            if (stat.cbSize.QuadPart > kMaxPdfBytes) return HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE);
            streamBuffer.resize((size_t)stat.cbSize.QuadPart);
            LARGE_INTEGER zero{};
            stream->Seek(zero, STREAM_SEEK_SET, nullptr);
            ULONG read = 0;
            stream->Read(streamBuffer.data(), (ULONG)streamBuffer.size(), &read);
            streamBuffer.resize(read);
        }
    }

    try {
        auto fut = std::async(std::launch::async, [pathStr, streamBuffer, width, height]() -> HBITMAP {
            auto doc = LoadDocMTA(pathStr, streamBuffer);
            if (!doc || doc.PageCount() == 0) return nullptr;

            auto page0 = doc.GetPage(0);
            auto size = page0.Size();
            if (size.Width <= 0.0f || size.Height <= 0.0f) return nullptr;

            float scaleX = (float)width / size.Width;
            float scaleY = (float)height / size.Height;
            float scale = (std::min)(scaleX, scaleY);
            UINT dw = (std::max)(1U, (UINT)(size.Width * scale));
            UINT dh = (std::max)(1U, (UINT)(size.Height * scale));

            HBITMAP hbmp = nullptr;
            if (SUCCEEDED(RenderPdfPageToHBitmap(page0, dw, dh, &hbmp))) {
                return hbmp;
            }
            return nullptr;
        });

        HBITMAP bmp = fut.get();
        if (bmp) {
            *outBitmap = bmp;
            return S_OK;
        }
        return E_FAIL;
    } catch (...) {
        return E_FAIL;
    }
}

HRESULT RenderPdfToWindow(LPCWSTR filePath, IStream* stream, HWND parentHwnd) {
    if (!IsWindow(parentHwnd)) return E_INVALIDARG;

    std::wstring pathStr = (filePath && *filePath) ? filePath : L"";
    std::vector<uint8_t> streamBuffer;
    if (pathStr.empty() && stream) {
        STATSTG stat{};
        if (SUCCEEDED(stream->Stat(&stat, STATFLAG_NONAME)) && stat.cbSize.QuadPart > 0) {
            constexpr ULONGLONG kMaxPdfBytes = 256ULL * 1024ULL * 1024ULL;
            if (stat.cbSize.QuadPart > kMaxPdfBytes) return HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE);
            streamBuffer.resize((size_t)stat.cbSize.QuadPart);
            LARGE_INTEGER zero{};
            stream->Seek(zero, STREAM_SEEK_SET, nullptr);
            ULONG read = 0;
            stream->Read(streamBuffer.data(), (ULONG)streamBuffer.size(), &read);
            streamBuffer.resize(read);
        }
    }

    try {
        // Offload WinRT async load to MTA worker to avoid STA deadlock
        struct DocResult {
            winrt::Windows::Data::Pdf::PdfDocument doc{nullptr};
            uint32_t count{0};
            std::vector<std::pair<float, float>> pageSizes;
        };

        auto fut = std::async(std::launch::async, [pathStr, streamBuffer]() -> DocResult {
            DocResult res;
            res.doc = LoadDocMTA(pathStr, streamBuffer);
            if (res.doc) {
                res.count = res.doc.PageCount();
                res.pageSizes.resize(res.count);
                for (uint32_t i = 0; i < res.count; ++i) {
                    try {
                        auto p = res.doc.GetPage(i);
                        auto s = p.Size();
                        res.pageSizes[i] = {s.Width, s.Height};
                    } catch (...) {
                        res.pageSizes[i] = {612.0f, 792.0f};
                    }
                }
            }
            return res;
        });

        DocResult res = fut.get();
        if (!res.doc || res.count == 0) return E_FAIL;

        HINSTANCE hInst = (HINSTANCE)GetWindowLongPtrW(parentHwnd, GWLP_HINSTANCE);
        if (!hInst) hInst = GetModuleHandleW(nullptr);

        WNDCLASSEXW wc{sizeof(wc)};
        if (!GetClassInfoExW(hInst, PDF_PREVIEW_WINDOW_CLASS, &wc)) {
            wc.lpfnWndProc = PdfWndProc;
            wc.hInstance = hInst;
            wc.hCursor = LoadCursorW(nullptr, (LPCWSTR)IDC_ARROW);
            wc.lpszClassName = PDF_PREVIEW_WINDOW_CLASS;
            RegisterClassExW(&wc);
        }

        RECT rc{};
        GetClientRect(parentHwnd, &rc);
        int w = rc.right - rc.left;
        int h = rc.bottom - rc.top;
        if (w <= 0) w = 200;
        if (h <= 0) h = 200;

        HWND childHwnd = CreateWindowExW(0, PDF_PREVIEW_WINDOW_CLASS, L"",
                                         WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 0, 0,
                                         w, h, parentHwnd, nullptr, hInst, nullptr);

        if (!childHwnd) return HRESULT_FROM_WIN32(GetLastError());

        ApplyThemeToWindow(parentHwnd);
        ApplyThemeToWindow(childHwnd);

        auto state = new PdfPreviewState();
        state->filePath = pathStr;
        state->fileBuffer = std::move(streamBuffer);
        state->doc = res.doc;
        state->pageCount = res.count;
        state->pages.resize(res.count);

        for (uint32_t i = 0; i < res.count; ++i) {
            state->pages[i].origW = res.pageSizes[i].first > 0.0f ? res.pageSizes[i].first : 612.0f;
            state->pages[i].origH = res.pageSizes[i].second > 0.0f ? res.pageSizes[i].second : 792.0f;
        }

        SetWindowLongPtrW(childHwnd, GWLP_USERDATA, (LONG_PTR)state);
        UpdateLayout(childHwnd, state);
        InvalidateRect(childHwnd, nullptr, TRUE);
        return S_OK;
    } catch (...) {
        return E_FAIL;
    }
}
