// SPDX-License-Identifier: MIT
// FontRender.cpp: ShellThumbs thumbnail and preview renderer for font formats.
#include "FontRender.h"
#include <shlwapi.h>
#include <dwmapi.h>
#include <uxtheme.h>
#include <vector>
#include <string>
#include <algorithm>
#include <cwctype>

#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "uxtheme.lib")

namespace {

static const wchar_t* const FONT_PREVIEW_WINDOW_CLASS = L"ShellThumbsFontPreviewClass";

static uint16_t ReadBE16(const uint8_t* p) {
    return ((uint16_t)p[0] << 8) | (uint16_t)p[1];
}

static uint32_t ReadBE32(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

struct FontInfo {
    std::wstring familyName;
    std::wstring styleName;
    std::wstring fullName;
};

static bool ParseOpenTypeNames(const uint8_t* data, size_t size, FontInfo& info) {
    if (size < 12) return false;
    uint16_t numTables = ReadBE16(data + 4);
    if (size < 12 + numTables * 16) return false;

    uint32_t nameTableOffset = 0;
    uint32_t nameTableLength = 0;

    for (uint16_t i = 0; i < numTables; ++i) {
        const uint8_t* tableRec = data + 12 + i * 16;
        if (memcmp(tableRec, "name", 4) == 0) {
            nameTableOffset = ReadBE32(tableRec + 8);
            nameTableLength = ReadBE32(tableRec + 12);
            break;
        }
    }

    if (!nameTableOffset || nameTableLength < 6 || (uint64_t)nameTableOffset + nameTableLength > size) return false;

    const uint8_t* nt = data + nameTableOffset;
    uint16_t count = ReadBE16(nt + 2);
    uint16_t stringOffset = ReadBE16(nt + 4);
    if (6 + (size_t)count * 12 > nameTableLength || stringOffset > nameTableLength) return false;
    const uint8_t* strStorage = nt + stringOffset;

    for (uint16_t i = 0; i < count; ++i) {
        const uint8_t* nr = nt + 6 + i * 12;
        uint16_t platformId = ReadBE16(nr);
        uint16_t encodingId = ReadBE16(nr + 2);
        uint16_t nameId = ReadBE16(nr + 6);
        uint16_t len = ReadBE16(nr + 8);
        uint16_t off = ReadBE16(nr + 10);

        if ((size_t)stringOffset + off + len > nameTableLength) continue;

        if ((platformId == 3 && (encodingId == 1 || encodingId == 10)) || platformId == 0) {
            std::wstring s;
            for (uint32_t c = 0; c + 1 < len; c += 2) {
                s.push_back((wchar_t)ReadBE16(strStorage + off + c));
            }
            if (nameId == 1 && info.familyName.empty())
                info.familyName = s;
            else if (nameId == 2 && info.styleName.empty())
                info.styleName = s;
            else if (nameId == 4 && info.fullName.empty())
                info.fullName = s;
        } else if (platformId == 1 && encodingId == 0) {
            std::wstring s;
            for (uint16_t c = 0; c < len; ++c) {
                s.push_back((wchar_t)strStorage[off + c]);
            }
            if (nameId == 1 && info.familyName.empty())
                info.familyName = s;
            else if (nameId == 2 && info.styleName.empty())
                info.styleName = s;
            else if (nameId == 4 && info.fullName.empty())
                info.fullName = s;
        }
    }

    if (info.familyName.empty() && !info.fullName.empty()) {
        info.familyName = info.fullName;
    }

    return !info.familyName.empty() || !info.fullName.empty();
}

static bool ReadStreamBytes(IStream* stream, std::vector<uint8_t>& data) {
    if (!stream) return false;
    STATSTG stat{};
    if (FAILED(stream->Stat(&stat, STATFLAG_NONAME))) return false;
    ULONGLONG sz = stat.cbSize.QuadPart;
    if (sz == 0 || sz > 100 * 1024 * 1024) return false;

    data.resize((size_t)sz);
    LARGE_INTEGER zero{};
    stream->Seek(zero, STREAM_SEEK_SET, nullptr);
    ULONG readBytes = 0;
    if (FAILED(stream->Read(data.data(), (ULONG)sz, &readBytes)) || readBytes != sz) {
        return false;
    }
    return true;
}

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
    return true;
}

static void GetStyleWeightAndItalic(const std::wstring& styleName, int& weight, BOOL& italic) {
    weight = FW_NORMAL;
    italic = FALSE;
    if (styleName.empty()) return;

    std::wstring s = styleName;
    std::transform(s.begin(), s.end(), s.begin(), ::towlower);
    if (s.find(L"bold") != std::wstring::npos) {
        weight = FW_BOLD;
    } else if (s.find(L"semibold") != std::wstring::npos || s.find(L"semi-bold") != std::wstring::npos ||
               s.find(L"medium") != std::wstring::npos) {
        weight = FW_SEMIBOLD;
    } else if (s.find(L"black") != std::wstring::npos || s.find(L"heavy") != std::wstring::npos) {
        weight = FW_HEAVY;
    } else if (s.find(L"light") != std::wstring::npos || s.find(L"thin") != std::wstring::npos) {
        weight = FW_LIGHT;
    }

    if (s.find(L"italic") != std::wstring::npos || s.find(L"oblique") != std::wstring::npos) {
        italic = TRUE;
    }
}

static HFONT CreateCustomFont(const FontInfo& info, int height, int weight = FW_NORMAL, BOOL italic = FALSE) {
    const wchar_t* face = !info.familyName.empty() ? info.familyName.c_str()
                                                   : (!info.fullName.empty() ? info.fullName.c_str() : L"Arial");
    return CreateFontW(height, 0, 0, 0, weight, italic, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                       CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face);
}

// -------------------------------------------------------------
// Thumbnail Specimen Card ("AaBb" centered card)
// -------------------------------------------------------------
static HBITMAP RenderFontSpecimenCard(const std::wstring& familyName, UINT width, UINT height) {
    HDC screenDc = GetDC(nullptr);
    HDC memDc = CreateCompatibleDC(screenDc);

    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = (LONG)width;
    bi.bmiHeader.biHeight = -(LONG)height; // top-down
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HBITMAP hbmp = CreateDIBSection(screenDc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screenDc);

    if (!hbmp || !bits) {
        if (hbmp) DeleteObject(hbmp);
        DeleteDC(memDc);
        return nullptr;
    }

    HGDIOBJ oldBmp = SelectObject(memDc, hbmp);

    // Dark sleek background #1E1E1E
    RECT rcFull{0, 0, (LONG)width, (LONG)height};
    HBRUSH bgBrush = CreateSolidBrush(RGB(30, 30, 30));
    FillRect(memDc, &rcFull, bgBrush);
    DeleteObject(bgBrush);

    SetBkMode(memDc, TRANSPARENT);

    // Primary specimen "AaBb" in the actual font - centered
    int heroSize = (int)(height * 0.44f);
    HFONT customFont =
        CreateFontW(heroSize, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                    CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, familyName.c_str());
    HGDIOBJ oldFont = SelectObject(memDc, customFont);
    SetTextColor(memDc, RGB(255, 255, 255));
    RECT rcHero{6, 6, (LONG)width - 6, (LONG)height - 6};
    DrawTextW(memDc, L"AaBb", -1, &rcHero, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    // Ensure 0xFF alpha for 32-bit DIB
    DWORD* p = (DWORD*)bits;
    for (size_t i = 0; i < (size_t)width * height; ++i) {
        p[i] |= 0xFF000000;
    }

    SelectObject(memDc, oldFont);
    DeleteObject(customFont);
    SelectObject(memDc, oldBmp);
    DeleteDC(memDc);

    return hbmp;
}

// -------------------------------------------------------------
// Interactive Preview Pane Sheet
// -------------------------------------------------------------
struct FontPreviewData {
    std::vector<uint8_t> fontData;
    FontInfo info;
    HANDLE hFontRes = nullptr;
    std::wstring formatType;
    std::wstring fileName;
    int scrollY = 0;
    int contentHeight = 0;
};

static void DrawFontPreviewSheet(HWND hwnd, HDC hdc, FontPreviewData* data) {
    if (!data) return;

    RECT rcClient{};
    GetClientRect(hwnd, &rcClient);
    int clientW = rcClient.right - rcClient.left;
    int clientH = rcClient.bottom - rcClient.top;
    if (clientW <= 0 || clientH <= 0) return;

    bool isDark = ShouldUseDarkMode();
    COLORREF bgCol = isDark ? RGB(25, 25, 25) : RGB(255, 255, 255);
    COLORREF titleCol = isDark ? RGB(255, 255, 255) : RGB(20, 20, 20);
    COLORREF subtitleCol = isDark ? RGB(155, 155, 155) : RGB(115, 115, 115);
    COLORREF headerBorderCol = isDark ? RGB(46, 46, 46) : RGB(225, 225, 225);
    COLORREF sectionLineCol = isDark ? RGB(40, 40, 40) : RGB(230, 230, 230);
    COLORREF alphaTextCol = isDark ? RGB(225, 225, 225) : RGB(30, 30, 30);
    COLORREF specimenTextCol = isDark ? RGB(255, 255, 255) : RGB(10, 10, 10);

    HDC memDc = CreateCompatibleDC(hdc);
    HBITMAP memBmp = CreateCompatibleBitmap(hdc, clientW, clientH);
    HGDIOBJ oldBmp = SelectObject(memDc, memBmp);

    // 1. Background
    HBRUSH bgBrush = CreateSolidBrush(bgCol);
    FillRect(memDc, &rcClient, bgBrush);
    DeleteObject(bgBrush);

    SetBkMode(memDc, TRANSPARENT);

    // Margins
    int padX = 24;
    int contentW = clientW - padX * 2;
    if (contentW < 40) contentW = 40;

    int curY = 20 - data->scrollY;

    // 2. Header: Title (Font Name) & Subtitle
    HFONT hTitleFont =
        CreateFontW(-18, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                    CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI Variable Display");
    HGDIOBJ oldFont = SelectObject(memDc, hTitleFont);
    SetTextColor(memDc, titleCol);

    std::wstring displayTitle = !data->info.fullName.empty()
                                    ? data->info.fullName
                                    : (!data->info.familyName.empty() ? data->info.familyName : data->fileName);

    RECT rcTitle{padX, curY, padX + contentW, curY + 26};
    DrawTextW(memDc, displayTitle.c_str(), -1, &rcTitle, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    curY += 28;

    HFONT hSubFont = CreateFontW(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                 CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    SelectObject(memDc, hSubFont);
    SetTextColor(memDc, subtitleCol);

    std::wstring subText = data->formatType;
    if (!data->info.styleName.empty()) {
        subText += L" \x2022 " + data->info.styleName;
    }
    RECT rcSub{padX, curY, padX + contentW, curY + 18};
    DrawTextW(memDc, subText.c_str(), -1, &rcSub, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    curY += 24;

    // Header divider line across
    HPEN hHeaderPen = CreatePen(PS_SOLID, 1, headerBorderCol);
    HGDIOBJ oldPen = SelectObject(memDc, hHeaderPen);
    MoveToEx(memDc, padX, curY, nullptr);
    LineTo(memDc, padX + contentW, curY);
    SelectObject(memDc, oldPen);
    DeleteObject(hHeaderPen);
    curY += 20;

    // Determine font weight & style for custom font
    int fontWeight = FW_NORMAL;
    BOOL isItalic = FALSE;
    GetStyleWeightAndItalic(data->info.styleName, fontWeight, isItalic);

    // 3. Alphabet and Numbers section
    int alphaFontSize = (std::clamp)((int)(clientW * 0.038f), 15, 22);
    HFONT hAlphaFont = CreateCustomFont(data->info, -alphaFontSize, fontWeight, isItalic);
    SelectObject(memDc, hAlphaFont);
    SetTextColor(memDc, alphaTextCol);

    // Line 1: abcdefghijklmnopqrstuvwxyz ABCDEFGHIJKLMNOPQRSTUVWXYZ
    RECT rcAlpha{padX, curY, padX + contentW, curY + 500};
    int hAlpha = DrawTextW(memDc, L"abcdefghijklmnopqrstuvwxyz ABCDEFGHIJKLMNOPQRSTUVWXYZ", -1, &rcAlpha,
                           DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);
    curY += hAlpha + 10;

    // Line 2: 1234567890.:,;'" (!?) +-x/=
    RECT rcNums{padX, curY, padX + contentW, curY + 500};
    int hNums = DrawTextW(memDc, L"1234567890.:,;'\" (!?) +-x/=", -1, &rcNums, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);
    curY += hNums + 18;

    // Subtle Section Divider Line
    HPEN hSectionPen = CreatePen(PS_SOLID, 1, sectionLineCol);
    oldPen = SelectObject(memDc, hSectionPen);
    MoveToEx(memDc, padX, curY, nullptr);
    LineTo(memDc, padX + contentW, curY);
    SelectObject(memDc, oldPen);
    DeleteObject(hSectionPen);
    curY += 22;

    // 4. Windows Font Viewer Waterfall Specimen (12, 18, 24, 36, 48, 60, 72 pt)
    static const int kWaterfallSizes[] = {12, 18, 24, 36, 48, 60, 72};
    int dpiY = GetDeviceCaps(memDc, LOGPIXELSY);
    if (dpiY <= 0) dpiY = 96;
    const int labelW = 34;
    const int textX = padX + labelW;
    const int textW = (std::max)(40, contentW - labelW);

    for (int pt : kWaterfallSizes) {
        int pxHeight = MulDiv(pt, dpiY, 72);
        HFONT hWfFont = CreateCustomFont(data->info, -pxHeight, fontWeight, isItalic);

        // Draw point-size label on the left
        wchar_t lblBuf[16];
        swprintf_s(lblBuf, L"%d", pt);
        SelectObject(memDc, hSubFont);
        SetTextColor(memDc, subtitleCol);
        RECT rcLbl{padX, curY + (std::max)(0, (pxHeight - 14) / 3), padX + labelW - 6, curY + pxHeight + 8};
        DrawTextW(memDc, lblBuf, -1, &rcLbl, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);

        // Draw specimen line in target font
        SelectObject(memDc, hWfFont);
        SetTextColor(memDc, specimenTextCol);
        RECT rcSpecimen{textX, curY, textX + textW, curY + pxHeight * 2 + 16};
        int hSpecimen = DrawTextW(memDc, L"The quick brown fox jumps over the lazy dog. 1234567890", -1, &rcSpecimen,
                                  DT_LEFT | DT_SINGLELINE | DT_NOPREFIX);
        curY += (std::max)(hSpecimen, pxHeight) + (pt >= 48 ? 14 : 10);

        SelectObject(memDc, hSubFont);
        DeleteObject(hWfFont);
    }
    curY += 14;

    // Total content height without scroll offset
    data->contentHeight = curY + data->scrollY;

    // Cleanup fonts
    SelectObject(memDc, oldFont);
    DeleteObject(hTitleFont);
    DeleteObject(hSubFont);
    DeleteObject(hAlphaFont);

    // Blit to screen
    BitBlt(hdc, 0, 0, clientW, clientH, memDc, 0, 0, SRCCOPY);

    SelectObject(memDc, oldBmp);
    DeleteObject(memBmp);
    DeleteDC(memDc);
}

static void UpdateFontScrollBars(HWND hwnd, FontPreviewData* data) {
    if (!data) return;
    RECT rc;
    GetClientRect(hwnd, &rc);
    int clientH = rc.bottom - rc.top;

    SCROLLINFO si{sizeof(si)};
    si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
    si.nMin = 0;
    si.nMax = (std::max)(0, data->contentHeight);
    si.nPage = (UINT)(std::max)(1, clientH);
    si.nPos = data->scrollY;
    SetScrollInfo(hwnd, SB_VERT, &si, TRUE);
}

static void ApplyFontScrollBarTheme(HWND hwnd) {
    static thread_local bool s_inApply = false;
    if (s_inApply || !hwnd) return;
    s_inApply = true;
    bool isDark = ShouldUseDarkMode();
    BOOL darkVal = isDark ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &darkVal, sizeof(darkVal));
    SetWindowTheme(hwnd, isDark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
    s_inApply = false;
}

static LRESULT CALLBACK FontPreviewWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    FontPreviewData* data = reinterpret_cast<FontPreviewData*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));

    switch (msg) {
    case WM_NCCREATE: {
        CREATESTRUCTW* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        data = reinterpret_cast<FontPreviewData*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(data));
        return TRUE;
    }

    case WM_CREATE:
        ApplyFontScrollBarTheme(hwnd);
        return 0;

    case WM_SETTINGCHANGE:
        ApplyFontScrollBarTheme(hwnd);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        DrawFontPreviewSheet(hwnd, hdc, data);
        UpdateFontScrollBars(hwnd, data);
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_PRINT:
    case WM_PRINTCLIENT: {
        DrawFontPreviewSheet(hwnd, reinterpret_cast<HDC>(wp), data);
        return 0;
    }

    case WM_SIZE: {
        if (data) {
            RECT rc;
            GetClientRect(hwnd, &rc);
            int clientH = rc.bottom - rc.top;
            int maxScroll = (std::max)(0, data->contentHeight - clientH);
            if (data->scrollY > maxScroll) data->scrollY = maxScroll;
            UpdateFontScrollBars(hwnd, data);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }

    case WM_VSCROLL: {
        if (!data) return 0;
        RECT rc;
        GetClientRect(hwnd, &rc);
        int clientH = rc.bottom - rc.top;
        int maxScroll = (std::max)(0, data->contentHeight - clientH);

        int pos = data->scrollY;
        switch (LOWORD(wp)) {
        case SB_LINEUP:
            pos -= 30;
            break;
        case SB_LINEDOWN:
            pos += 30;
            break;
        case SB_PAGEUP:
            pos -= clientH;
            break;
        case SB_PAGEDOWN:
            pos += clientH;
            break;
        case SB_THUMBTRACK:
        case SB_THUMBPOSITION:
            pos = HIWORD(wp);
            break;
        }
        pos = (std::clamp)(pos, 0, maxScroll);
        if (pos != data->scrollY) {
            data->scrollY = pos;
            SetScrollPos(hwnd, SB_VERT, pos, TRUE);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }

    case WM_MOUSEWHEEL: {
        if (!data) return 0;
        RECT rc;
        GetClientRect(hwnd, &rc);
        int clientH = rc.bottom - rc.top;
        int maxScroll = (std::max)(0, data->contentHeight - clientH);

        int delta = GET_WHEEL_DELTA_WPARAM(wp);
        int newPos = (std::clamp)(data->scrollY - (delta / WHEEL_DELTA) * 40, 0, maxScroll);
        if (newPos != data->scrollY) {
            data->scrollY = newPos;
            SetScrollPos(hwnd, SB_VERT, newPos, TRUE);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }

    case WM_DESTROY: {
        if (data) {
            if (data->hFontRes) {
                RemoveFontMemResourceEx(data->hFontRes);
                data->hFontRes = nullptr;
            }
            delete data;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        }
        return 0;
    }

    default:
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

static void RegisterFontPreviewClass() {
    static bool s_registered = false;
    if (s_registered) return;

    HINSTANCE hInst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{sizeof(wc)};
    if (!GetClassInfoExW(hInst, FONT_PREVIEW_WINDOW_CLASS, &wc)) {
        wc.lpfnWndProc = FontPreviewWndProc;
        wc.hInstance = hInst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = FONT_PREVIEW_WINDOW_CLASS;
        RegisterClassExW(&wc);
    }
    s_registered = true;
}

static HRESULT RenderFontCommonToBitmap(const std::vector<uint8_t>& data, UINT width, UINT height, HBITMAP* outBitmap) {
    if (data.empty() || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;

    FontInfo fi;
    if (!ParseOpenTypeNames(data.data(), data.size(), fi)) {
        return E_FAIL;
    }

    DWORD numFonts = 0;
    HANDLE hRes = AddFontMemResourceEx((void*)data.data(), (DWORD)data.size(), 0, &numFonts);

    HBITMAP hbmp = RenderFontSpecimenCard(fi.familyName, width, height);

    if (hRes) RemoveFontMemResourceEx(hRes);

    if (!hbmp) return E_FAIL;
    *outBitmap = hbmp;
    return S_OK;
}

static HRESULT RenderFontCommonToWindow(std::vector<uint8_t>&& data, const std::wstring& formatType,
                                        const std::wstring& fileName, HWND parentHwnd) {
    if (data.empty() || !IsWindow(parentHwnd)) return E_INVALIDARG;

    RegisterFontPreviewClass();

    FontInfo fi;
    ParseOpenTypeNames(data.data(), data.size(), fi);

    DWORD numFonts = 0;
    HANDLE hRes = AddFontMemResourceEx((void*)data.data(), (DWORD)data.size(), 0, &numFonts);

    FontPreviewData* pData = new FontPreviewData();
    pData->fontData = std::move(data);
    pData->info = std::move(fi);
    pData->hFontRes = hRes;
    pData->formatType = formatType;
    pData->fileName = fileName;

    HWND existingChild = FindWindowExW(parentHwnd, nullptr, FONT_PREVIEW_WINDOW_CLASS, nullptr);
    if (existingChild) {
        DestroyWindow(existingChild);
    }

    RECT rc;
    GetClientRect(parentHwnd, &rc);

    HWND child = CreateWindowExW(
        0, FONT_PREVIEW_WINDOW_CLASS, L"", WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | WS_CLIPCHILDREN | WS_VSCROLL, 0, 0,
        rc.right - rc.left, rc.bottom - rc.top, parentHwnd, nullptr, GetModuleHandleW(nullptr), pData);

    if (!child) {
        if (hRes) RemoveFontMemResourceEx(hRes);
        delete pData;
        return E_FAIL;
    }

    ShowWindow(child, SW_SHOW);
    UpdateWindow(child);
    return S_OK;
}

} // namespace

// --- TTF Implementations ---

HRESULT RenderTtfStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    std::vector<uint8_t> data;
    if (!ReadStreamBytes(stream, data)) return E_FAIL;
    return RenderFontCommonToBitmap(data, width, height, outBitmap);
}

HRESULT RenderTtfToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!filePath || !outBitmap) return E_INVALIDARG;
    IStream* stream = nullptr;
    HRESULT hr = SHCreateStreamOnFileEx(filePath, STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL, FALSE,
                                        nullptr, &stream);
    if (FAILED(hr)) return hr;
    hr = RenderTtfStreamToBitmap(stream, width, height, outBitmap);
    stream->Release();
    return hr;
}

HRESULT RenderTtfStreamToWindow(IStream* stream, HWND hwnd) {
    std::vector<uint8_t> data;
    if (!ReadStreamBytes(stream, data)) return E_FAIL;
    std::wstring fn = L"Font.ttf";
    STATSTG stat{};
    if (SUCCEEDED(stream->Stat(&stat, STATFLAG_DEFAULT)) && stat.pwcsName) {
        LPCWSTR slash = wcsrchr(stat.pwcsName, L'\\');
        fn = slash ? (slash + 1) : stat.pwcsName;
        CoTaskMemFree(stat.pwcsName);
    }
    return RenderFontCommonToWindow(std::move(data), L"TrueType Font", fn, hwnd);
}

HRESULT RenderTtfToWindow(const wchar_t* filePath, HWND hwnd) {
    if (!filePath || !IsWindow(hwnd)) return E_INVALIDARG;
    IStream* stream = nullptr;
    HRESULT hr = SHCreateStreamOnFileEx(filePath, STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL, FALSE,
                                        nullptr, &stream);
    if (FAILED(hr)) return hr;

    std::vector<uint8_t> data;
    if (!ReadStreamBytes(stream, data)) {
        stream->Release();
        return E_FAIL;
    }
    stream->Release();

    LPCWSTR slash = wcsrchr(filePath, L'\\');
    std::wstring fn = slash ? (slash + 1) : filePath;
    return RenderFontCommonToWindow(std::move(data), L"TrueType Font", fn, hwnd);
}

// --- OTF Implementations ---

HRESULT RenderOtfStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    std::vector<uint8_t> data;
    if (!ReadStreamBytes(stream, data)) return E_FAIL;
    return RenderFontCommonToBitmap(data, width, height, outBitmap);
}

HRESULT RenderOtfToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!filePath || !outBitmap) return E_INVALIDARG;
    IStream* stream = nullptr;
    HRESULT hr = SHCreateStreamOnFileEx(filePath, STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL, FALSE,
                                        nullptr, &stream);
    if (FAILED(hr)) return hr;
    hr = RenderOtfStreamToBitmap(stream, width, height, outBitmap);
    stream->Release();
    return hr;
}

HRESULT RenderOtfStreamToWindow(IStream* stream, HWND hwnd) {
    std::vector<uint8_t> data;
    if (!ReadStreamBytes(stream, data)) return E_FAIL;
    std::wstring fn = L"Font.otf";
    STATSTG stat{};
    if (SUCCEEDED(stream->Stat(&stat, STATFLAG_DEFAULT)) && stat.pwcsName) {
        LPCWSTR slash = wcsrchr(stat.pwcsName, L'\\');
        fn = slash ? (slash + 1) : stat.pwcsName;
        CoTaskMemFree(stat.pwcsName);
    }
    return RenderFontCommonToWindow(std::move(data), L"OpenType Font", fn, hwnd);
}

HRESULT RenderOtfToWindow(const wchar_t* filePath, HWND hwnd) {
    if (!filePath || !IsWindow(hwnd)) return E_INVALIDARG;
    IStream* stream = nullptr;
    HRESULT hr = SHCreateStreamOnFileEx(filePath, STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL, FALSE,
                                        nullptr, &stream);
    if (FAILED(hr)) return hr;

    std::vector<uint8_t> data;
    if (!ReadStreamBytes(stream, data)) {
        stream->Release();
        return E_FAIL;
    }
    stream->Release();

    LPCWSTR slash = wcsrchr(filePath, L'\\');
    std::wstring fn = slash ? (slash + 1) : filePath;
    return RenderFontCommonToWindow(std::move(data), L"OpenType Font", fn, hwnd);
}
