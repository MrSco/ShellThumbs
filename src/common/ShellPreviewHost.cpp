// SPDX-License-Identifier: MIT
// ShellPreviewHost.cpp: Double-buffered Win32 preview canvas host with aspect-fit rendering.
#include "ShellPreviewHost.h"
#include "ZipExtractor.h"
#include <algorithm>

namespace ShellThumbs {

static const wchar_t* HOST_WND_CLASS = L"ShellThumbsPreviewHostWindow";

ShellPreviewHost::ShellPreviewHost() {
    RefreshBackgroundBrush();
}

void ShellPreviewHost::RefreshBackgroundBrush() {
    bool dark = IsHostDarkMode();
    if (bgBrush_ && dark == isDarkMode_) return;
    isDarkMode_ = dark;
    if (bgBrush_) DeleteObject(bgBrush_);
    bgBrush_ = CreateSolidBrush(isDarkMode_ ? RGB(25, 25, 25) : RGB(255, 255, 255));
}

ShellPreviewHost::~ShellPreviewHost() {
    Destroy();
    if (bgBrush_) {
        DeleteObject(bgBrush_);
        bgBrush_ = nullptr;
    }
}

HRESULT ShellPreviewHost::Create(HWND parent, const RECT& rect) {
    if (!parent) return E_INVALIDARG;
    parent_ = parent;

    HMODULE hInst = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(&WndProc), &hInst)) {
        hInst = GetModuleHandleW(nullptr);
    }

    WNDCLASSEXW wc{sizeof(wc)};
    if (!GetClassInfoExW(hInst, HOST_WND_CLASS, &wc)) {
        wc.lpfnWndProc = WndProc;
        wc.hInstance = hInst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = nullptr; // We paint custom in OnPaint
        wc.lpszClassName = HOST_WND_CLASS;
        if (!RegisterClassExW(&wc)) {
            DWORD err = GetLastError();
            if (err != ERROR_CLASS_ALREADY_EXISTS) {
                return HRESULT_FROM_WIN32(err);
            }
        }
    }

    int w = rect.right - rect.left;
    int h = rect.bottom - rect.top;
    if (w <= 0) w = 100;
    if (h <= 0) h = 100;

    hwnd_ = CreateWindowExW(0, HOST_WND_CLASS, L"", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
                            rect.left, rect.top, w, h, parent_, nullptr, hInst, this);

    if (!hwnd_) return HRESULT_FROM_WIN32(GetLastError());
    return S_OK;
}

void ShellPreviewHost::Destroy() {
    StopWatchingFile();
    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    if (cachedBmp_) {
        DeleteObject(cachedBmp_);
        cachedBmp_ = nullptr;
    }
    bmpW_ = 0;
    bmpH_ = 0;
}

void ShellPreviewHost::SetRect(const RECT& rect) {
    if (hwnd_) {
        int w = rect.right - rect.left;
        int h = rect.bottom - rect.top;
        MoveWindow(hwnd_, rect.left, rect.top, w, h, TRUE);
    }
}

void ShellPreviewHost::Show(int cmdShow) {
    if (hwnd_) {
        ShowWindow(hwnd_, cmdShow);
        UpdateWindow(hwnd_);
    }
}

void ShellPreviewHost::SetBitmapRenderCallback(PreviewBitmapRenderCallback cb) {
    renderCb_ = cb;
}

void ShellPreviewHost::SetStaticBitmap(HBITMAP hbmp) {
    if (cachedBmp_) {
        DeleteObject(cachedBmp_);
        cachedBmp_ = nullptr;
    }
    cachedBmp_ = hbmp;
    if (cachedBmp_) {
        BITMAP bm{};
        GetObjectW(cachedBmp_, sizeof(bm), &bm);
        bmpW_ = bm.bmWidth;
        bmpH_ = bm.bmHeight;
    } else {
        bmpW_ = 0;
        bmpH_ = 0;
    }
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void ShellPreviewHost::UpdateBitmap(UINT w, UINT h) {
    if (!renderCb_ || w == 0 || h == 0) return;
    UINT reqW = (std::max)(w, 512U);
    UINT reqH = (std::max)(h, 512U);
    HBITMAP newBmp = nullptr;
    HRESULT hr = renderCb_(reqW, reqH, &newBmp);
    if (SUCCEEDED(hr) && newBmp) {
        if (cachedBmp_) DeleteObject(cachedBmp_);
        cachedBmp_ = newBmp;
        BITMAP bm{};
        GetObjectW(cachedBmp_, sizeof(bm), &bm);
        bmpW_ = (UINT)bm.bmWidth;
        bmpH_ = (UINT)bm.bmHeight;
    }
}

void ShellPreviewHost::Refresh() {
    if (!hwnd_) return;
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    UINT w = (UINT)(std::max)(1L, rc.right - rc.left);
    UINT h = (UINT)(std::max)(1L, rc.bottom - rc.top);
    UpdateBitmap(w, h);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void ShellPreviewHost::StartWatchingFile(const std::wstring& filePath, std::function<void()> onFileChanged) {
    watchPath_ = filePath;
    fileChangedCb_ = onFileChanged;
    lastWriteTime_ = {0, 0};

    if (!watchPath_.empty()) {
        WIN32_FILE_ATTRIBUTE_DATA fad{};
        if (GetFileAttributesExW(watchPath_.c_str(), GetFileExInfoStandard, &fad)) {
            lastWriteTime_ = fad.ftLastWriteTime;
        }
    }

    if (hwnd_) {
        // 500ms lightweight poll timer: virtually 0 CPU/memory footprint
        SetTimer(hwnd_, 8888, 500, nullptr);
    }
}

void ShellPreviewHost::StopWatchingFile() {
    if (hwnd_) {
        KillTimer(hwnd_, 8888);
    }
    watchPath_.clear();
    fileChangedCb_ = nullptr;
    lastWriteTime_ = {0, 0};
}

void ShellPreviewHost::OnPaint(HDC hdc) {
    RECT rcClient{};
    GetClientRect(hwnd_, &rcClient);
    int clientW = rcClient.right - rcClient.left;
    int clientH = rcClient.bottom - rcClient.top;
    if (clientW <= 0 || clientH <= 0) return;

    // Double buffer
    HDC memDC = CreateCompatibleDC(hdc);
    if (!memDC) return;
    HBITMAP memBmp = CreateCompatibleBitmap(hdc, clientW, clientH);
    if (!memBmp) {
        DeleteDC(memDC);
        return;
    }
    HGDIOBJ oldMemBmp = SelectObject(memDC, memBmp);

    // Fill background using cached brush (refreshed on WM_SETTINGCHANGE/WM_THEMECHANGED)
    if (bgBrush_) {
        FillRect(memDC, &rcClient, bgBrush_);
    }

    // Draw cached bitmap
    if (cachedBmp_ && bmpW_ > 0 && bmpH_ > 0) {
        HDC bmpDC = CreateCompatibleDC(hdc);
        if (bmpDC) {
            HGDIOBJ oldBmp = SelectObject(bmpDC, cachedBmp_);

            // Calculate aspect fit centered with 30px horizontal padding to match Windows Explorer preview
            const int kPadX = 30;
            int availW = (std::max)(1, clientW - (kPadX * 2));
            int availH = (std::max)(1, clientH);

            float scaleX = (float)availW / (float)bmpW_;
            float scaleY = (float)availH / (float)bmpH_;
            float scale = (std::min)(scaleX, scaleY);
            int drawW = (int)(bmpW_ * scale);
            int drawH = (int)(bmpH_ * scale);
            int dstX = kPadX + (availW - drawW) / 2;
            int dstY = (availH - drawH) / 2;

            SetStretchBltMode(memDC, HALFTONE);
            SetBrushOrgEx(memDC, 0, 0, nullptr);
            StretchBlt(memDC, dstX, dstY, drawW, drawH, bmpDC, 0, 0, bmpW_, bmpH_, SRCCOPY);

            SelectObject(bmpDC, oldBmp);
            DeleteDC(bmpDC);
        }
    }

    // Blit to screen
    BitBlt(hdc, 0, 0, clientW, clientH, memDC, 0, 0, SRCCOPY);

    SelectObject(memDC, oldMemBmp);
    DeleteObject(memBmp);
    DeleteDC(memDC);
}

LRESULT CALLBACK ShellPreviewHost::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    ShellPreviewHost* self = (ShellPreviewHost*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    if (!self && msg == WM_CREATE) {
        CREATESTRUCTW* cs = (CREATESTRUCTW*)lp;
        self = (ShellPreviewHost*)cs->lpCreateParams;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)self);
    }

    switch (msg) {
    case WM_ERASEBKGND:
        return 1; // Prevent flicker and black flashes

    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        if (self) {
            self->OnPaint(hdc);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_PRINT:
    case WM_PRINTCLIENT: {
        if (self) {
            self->OnPaint((HDC)wp);
        }
        return 0;
    }

    case WM_SIZE: {
        if (self) {
            UINT w = LOWORD(lp);
            UINT h = HIWORD(lp);
            HWND child = GetWindow(hwnd, GW_CHILD);
            if (child) {
                MoveWindow(child, 0, 0, w, h, TRUE);
            }
            if (w > 0 && h > 0) {
                // If dimensions changed significantly, re-render via callback
                if (self->renderCb_ &&
                    (std::abs((int)w - (int)self->bmpW_) > 32 || std::abs((int)h - (int)self->bmpH_) > 32)) {
                    self->UpdateBitmap(w, h);
                }
                InvalidateRect(hwnd, nullptr, FALSE);
            }
        }
        return 0;
    }

    case WM_THEMECHANGED:
    case WM_SETTINGCHANGE: {
        if (self) {
            self->RefreshBackgroundBrush();
            RECT rc{};
            GetClientRect(hwnd, &rc);
            UINT w = (UINT)(std::max)(1L, rc.right - rc.left);
            UINT h = (UINT)(std::max)(1L, rc.bottom - rc.top);
            self->UpdateBitmap(w, h);
            InvalidateRect(hwnd, nullptr, TRUE);
        }
        return 0;
    }

    case WM_TIMER: {
        if (wp == 8888 && self && !self->watchPath_.empty()) {
            WIN32_FILE_ATTRIBUTE_DATA fad{};
            if (GetFileAttributesExW(self->watchPath_.c_str(), GetFileExInfoStandard, &fad)) {
                if (CompareFileTime(&self->lastWriteTime_, &fad.ftLastWriteTime) != 0) {
                    self->lastWriteTime_ = fad.ftLastWriteTime;
                    if (self->fileChangedCb_) {
                        self->fileChangedCb_();
                    } else {
                        self->Refresh();
                    }
                }
            }
            return 0;
        }
        break;
    }

    case WM_NCDESTROY:
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        return 0;
    }

    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace ShellThumbs
