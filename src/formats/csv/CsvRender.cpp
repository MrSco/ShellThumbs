// SPDX-License-Identifier: MIT
// CsvRender.cpp: ShellThumbs thumbnail and preview renderer for csv formats.
#include "CsvRender.h"
#include <vector>
#include <string>
#include <algorithm>
#include <cwctype>
#include <shlwapi.h>
#include <dwmapi.h>
#include <uxtheme.h>

#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "uxtheme.lib")

namespace ShellThumbs {

namespace {

const wchar_t* const TABLE_PREVIEW_WINDOW_CLASS = L"ShellThumbsTablePreviewClass";

struct TableData {
    std::vector<std::vector<std::wstring>> rows;
    size_t maxCols = 0;
    std::wstring fileName;
    std::wstring formatType; // L"CSV" or L"TSV"
    uint64_t fileSize = 0;
    std::vector<bool> isNumericCol;
    std::vector<int> colWidths;
};

struct TableTheme {
    COLORREF bg;
    COLORREF cardBg;
    COLORREF infoBarBg;
    COLORREF infoBarBorder;
    COLORREF headerBg;
    COLORREF headerBorderBottom;
    COLORREF headerGridLine;
    COLORREF gutterBg;
    COLORREF gutterBorderRight;
    COLORREF rowBgEven;
    COLORREF rowBgOdd;
    COLORREF cellGridLine;
    COLORREF textPrimary;
    COLORREF textSecondary;
    COLORREF gutterEmptyText;
    COLORREF textHeader;
    COLORREF badgeBg;
    COLORREF badgeText;
};

static DWORD ReadCsvRegSetting(const wchar_t* name, DWORD defVal) {
    HKEY hKey = nullptr;
    DWORD val = defVal;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\ShellThumbs\\Settings", 0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        DWORD cb = sizeof(val);
        RegQueryValueExW(hKey, name, nullptr, nullptr, (LPBYTE)&val, &cb);
        RegCloseKey(hKey);
    }
    return val;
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

static TableTheme GetTableTheme(bool isDark) {
    TableTheme t;
    if (isDark) {
        t.bg = RGB(25, 25, 25);                 // #191919 (Standard Windows 11 Explorer dark background)
        t.cardBg = RGB(25, 25, 25);             // #191919
        t.infoBarBg = RGB(25, 25, 25);          // #191919
        t.infoBarBorder = RGB(46, 46, 46);      // #2E2E2E
        t.headerBg = RGB(32, 32, 32);           // #202020 (Standard Explorer ListView column header)
        t.headerBorderBottom = RGB(52, 52, 52); // #343434
        t.headerGridLine = RGB(44, 44, 44);     // #2C2C2C
        t.gutterBg = RGB(25, 25, 25);           // #191919
        t.gutterBorderRight = RGB(46, 46, 46);  // #2E2E2E
        t.rowBgEven = RGB(25, 25, 25);          // #191919 (Clean Explorer row)
        t.rowBgOdd = RGB(28, 28, 28);           // #1C1C1C (Subtle row contrast)
        t.cellGridLine = RGB(42, 42, 42);       // #2A2A2A (Subtle cell divider)
        t.textPrimary = RGB(235, 235, 235);     // #EBEBEB (Clean Segoe UI text)
        t.textSecondary = RGB(150, 150, 150);   // #969696
        t.gutterEmptyText = RGB(80, 80, 80);
        t.textHeader = RGB(245, 245, 245); // #F5F5F5
        t.badgeBg = RGB(35, 35, 35);
        t.badgeText = RGB(200, 200, 200);
    } else {
        t.bg = RGB(255, 255, 255);                 // #FFFFFF (Standard Windows Explorer light)
        t.cardBg = RGB(255, 255, 255);             // #FFFFFF
        t.infoBarBg = RGB(255, 255, 255);          // #FFFFFF
        t.infoBarBorder = RGB(230, 230, 230);      // #E6E6E6
        t.headerBg = RGB(243, 243, 243);           // #F3F3F3 (Explorer ListView header)
        t.headerBorderBottom = RGB(218, 218, 218); // #DADADA
        t.headerGridLine = RGB(225, 225, 225);     // #E1E1E1
        t.gutterBg = RGB(255, 255, 255);           // #FFFFFF
        t.gutterBorderRight = RGB(225, 225, 225);  // #E1E1E1
        t.rowBgEven = RGB(255, 255, 255);          // #FFFFFF
        t.rowBgOdd = RGB(250, 250, 250);           // #FAFAFA
        t.cellGridLine = RGB(230, 230, 230);       // #E6E6E6
        t.textPrimary = RGB(25, 25, 25);           // #191919
        t.textSecondary = RGB(120, 120, 120);      // #787878
        t.gutterEmptyText = RGB(190, 190, 190);
        t.textHeader = RGB(20, 20, 20); // #141414
        t.badgeBg = RGB(240, 240, 240);
        t.badgeText = RGB(80, 80, 80);
    }

    DWORD themeChoice = ReadCsvRegSetting(L"TableTheme", 0);
    if (themeChoice == 1) { // Clean Minimal
        t.rowBgOdd = t.rowBgEven;
    }
    return t;
}

static bool ReadStreamBytes(IStream* stream, std::vector<uint8_t>& out) {
    if (!stream) return false;
    STATSTG stat{};
    if (FAILED(stream->Stat(&stat, STATFLAG_NONAME))) return false;
    uint64_t size = stat.cbSize.QuadPart;
    if (size == 0 || size > 250 * 1024 * 1024) return false;

    LARGE_INTEGER zero{};
    stream->Seek(zero, STREAM_SEEK_SET, nullptr);
    out.resize((size_t)size);
    ULONG read = 0;
    if (FAILED(stream->Read(out.data(), (ULONG)size, &read)) || read == 0) return false;
    out.resize(read);
    return true;
}

static std::wstring DecodeToWString(const uint8_t* data, size_t len) {
    if (!data || len == 0) return L"";

    // UTF-8 BOM
    if (len >= 3 && data[0] == 0xEF && data[1] == 0xBB && data[2] == 0xBF) {
        data += 3;
        len -= 3;
    }
    // UTF-16 LE BOM
    else if (len >= 2 && data[0] == 0xFF && data[1] == 0xFE) {
        return std::wstring(reinterpret_cast<const wchar_t*>(data + 2), (len - 2) / sizeof(wchar_t));
    }
    // UTF-16 BE BOM
    else if (len >= 2 && data[0] == 0xFE && data[1] == 0xFF) {
        std::wstring ws;
        ws.reserve((len - 2) / 2);
        for (size_t i = 2; i + 1 < len; i += 2) {
            wchar_t ch = static_cast<wchar_t>((data[i] << 8) | data[i + 1]);
            ws.push_back(ch);
        }
        return ws;
    }

    // Try UTF-8 first
    int wideLen =
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, reinterpret_cast<const char*>(data), (int)len, nullptr, 0);
    if (wideLen > 0) {
        std::wstring ws(wideLen, 0);
        MultiByteToWideChar(CP_UTF8, 0, reinterpret_cast<const char*>(data), (int)len, &ws[0], wideLen);
        return ws;
    }

    // Fall back to ANSI (Windows-1252)
    wideLen = MultiByteToWideChar(CP_ACP, 0, reinterpret_cast<const char*>(data), (int)len, nullptr, 0);
    if (wideLen > 0) {
        std::wstring ws(wideLen, 0);
        MultiByteToWideChar(CP_ACP, 0, reinterpret_cast<const char*>(data), (int)len, &ws[0], wideLen);
        return ws;
    }

    return L"";
}

// RFC 4180 CSV / TSV Parser
static void ParseTable(const std::wstring& text, wchar_t delimiter, TableData& table) {
    table.rows.clear();
    table.maxCols = 0;

    DWORD maxRowsChoice = ReadCsvRegSetting(L"TableMaxRows", 1);
    size_t maxRowsAllowed = (maxRowsChoice == 0)   ? 100
                            : (maxRowsChoice == 1) ? 500
                            : (maxRowsChoice == 2) ? 1000
                                                   : 5000;

    std::vector<std::wstring> currentRow;
    std::wstring currentField;
    bool inQuotes = false;
    size_t i = 0;
    size_t n = text.size();

    while (i < n) {
        if (table.rows.size() >= maxRowsAllowed) {
            break;
        }

        wchar_t ch = text[i];

        if (inQuotes) {
            if (ch == L'"') {
                if (i + 1 < n && text[i + 1] == L'"') {
                    // Escaped quote
                    currentField.push_back(L'"');
                    i += 2;
                    continue;
                } else {
                    inQuotes = false;
                    ++i;
                    continue;
                }
            } else {
                currentField.push_back(ch);
                ++i;
                continue;
            }
        } else {
            if (ch == L'"') {
                inQuotes = true;
                ++i;
                continue;
            } else if (ch == delimiter) {
                currentRow.push_back(currentField);
                currentField.clear();
                ++i;
                continue;
            } else if (ch == L'\r') {
                if (i + 1 < n && text[i + 1] == L'\n') {
                    ++i;
                }
                currentRow.push_back(currentField);
                currentField.clear();
                table.rows.push_back(std::move(currentRow));
                currentRow.clear();
                ++i;
                continue;
            } else if (ch == L'\n') {
                currentRow.push_back(currentField);
                currentField.clear();
                table.rows.push_back(std::move(currentRow));
                currentRow.clear();
                ++i;
                continue;
            } else {
                currentField.push_back(ch);
                ++i;
                continue;
            }
        }
    }

    if (!currentField.empty() || !currentRow.empty()) {
        currentRow.push_back(currentField);
        table.rows.push_back(std::move(currentRow));
    }

    // Determine maxCols
    for (const auto& r : table.rows) {
        if (r.size() > table.maxCols) table.maxCols = r.size();
    }

    if (table.maxCols == 0) table.maxCols = 1;

    // Detect numeric columns
    table.isNumericCol.assign(table.maxCols, false);
    for (size_t col = 0; col < table.maxCols; ++col) {
        size_t numericCount = 0;
        size_t totalNonEmpty = 0;
        // Sample rows starting from row 1 (row 0 is usually header)
        for (size_t row = 1; row < table.rows.size() && row < 40; ++row) {
            if (col < table.rows[row].size()) {
                const std::wstring& val = table.rows[row][col];
                if (!val.empty()) {
                    totalNonEmpty++;
                    bool isNum = true;
                    bool hasDigit = false;
                    for (wchar_t c : val) {
                        if (std::iswdigit(c))
                            hasDigit = true;
                        else if (c == L'.' || c == L',' || c == L'-' || c == L'+' || c == L'$' || c == 0x20AC ||
                                 c == 0x00A3 || c == L'%')
                            continue;
                        else if (c == L' ' || c == L'\t')
                            continue;
                        else {
                            isNum = false;
                            break;
                        }
                    }
                    if (isNum && hasDigit) numericCount++;
                }
            }
        }
        if (totalNonEmpty > 0 && (numericCount * 100 / totalNonEmpty) >= 60) {
            table.isNumericCol[col] = true;
        }
    }
}

static void CalculateColumnWidths(HDC hdc, HFONT fontHeader, HFONT fontBody, TableData& table, int minColW, int maxColW,
                                  int padX) {
    table.colWidths.assign(table.maxCols, minColW);

    HGDIOBJ oldFont = SelectObject(hdc, fontHeader);
    if (!table.rows.empty()) {
        const auto& header = table.rows[0];
        for (size_t c = 0; c < header.size() && c < table.maxCols; ++c) {
            SIZE sz{};
            GetTextExtentPoint32W(hdc, header[c].c_str(), (int)header[c].size(), &sz);
            int w = sz.cx + padX * 2 + 10;
            if (w > table.colWidths[c]) table.colWidths[c] = w;
        }
    }

    SelectObject(hdc, fontBody);
    size_t sampleRows = (std::min)(table.rows.size(), (size_t)100);
    for (size_t r = 1; r < sampleRows; ++r) {
        for (size_t c = 0; c < table.rows[r].size() && c < table.maxCols; ++c) {
            SIZE sz{};
            GetTextExtentPoint32W(hdc, table.rows[r][c].c_str(), (int)table.rows[r][c].size(), &sz);
            int w = sz.cx + padX * 2 + 10;
            if (w > table.colWidths[c]) table.colWidths[c] = w;
        }
    }

    SelectObject(hdc, oldFont);

    for (size_t c = 0; c < table.maxCols; ++c) {
        if (table.colWidths[c] > maxColW) table.colWidths[c] = maxColW;
        if (table.colWidths[c] < minColW) table.colWidths[c] = minColW;
    }
}

// Window state for interactive preview
struct TablePreviewData {
    TableData table;
    HFONT fontTitle = nullptr;
    HFONT fontHeader = nullptr;
    HFONT fontBody = nullptr;
    HFONT fontGutter = nullptr;
    HFONT fontBadge = nullptr;

    int infoBarH = 40;
    int headerH = 34;
    int rowH = 30;
    int gutterW = 55;
    int padX = 14;

    int scrollY = 0;
    int scrollX = 0;
    int totalContentH = 0;
    int totalTableW = 0;
};

static void ApplyThemeToWindow(HWND hwnd) {
    static thread_local bool s_inApply = false;
    if (s_inApply) return;
    s_inApply = true;

    bool isDark = ShouldUseDarkMode();
    BOOL darkVal = isDark ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &darkVal, sizeof(darkVal));
    SetWindowTheme(hwnd, isDark ? L"DarkMode_Explorer" : L"Explorer", nullptr);

    s_inApply = false;
}

static void UpdateScrollbars(HWND hwnd, TablePreviewData* data) {
    if (!data) return;
    RECT rc;
    GetClientRect(hwnd, &rc);
    int clientW = rc.right - rc.left;
    int clientH = rc.bottom - rc.top;

    int tableViewH = (std::max)(0, clientH - data->infoBarH - data->headerH);
    int tableViewW = (std::max)(0, clientW - data->gutterW);

    SCROLLINFO siv{sizeof(siv)};
    siv.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
    siv.nMin = 0;
    siv.nMax = data->totalContentH;
    siv.nPage = tableViewH;
    siv.nPos = data->scrollY;
    SetScrollInfo(hwnd, SB_VERT, &siv, TRUE);

    SCROLLINFO sih{sizeof(sih)};
    sih.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
    sih.nMin = 0;
    sih.nMax = data->totalTableW;
    sih.nPage = tableViewW;
    sih.nPos = data->scrollX;
    SetScrollInfo(hwnd, SB_HORZ, &sih, TRUE);
}

static std::wstring FormatFileSizeString(uint64_t bytes) {
    wchar_t buf[64];
    if (bytes < 1024) {
        swprintf_s(buf, L"%llu B", bytes);
    } else if (bytes < 1024 * 1024) {
        swprintf_s(buf, L"%.1f KB", (double)bytes / 1024.0);
    } else {
        swprintf_s(buf, L"%.2f MB", (double)bytes / (1024.0 * 1024.0));
    }
    return buf;
}

static LRESULT CALLBACK TablePreviewWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    TablePreviewData* data = (TablePreviewData*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);

    switch (msg) {
    case WM_CREATE: {
        CREATESTRUCTW* cs = (CREATESTRUCTW*)lp;
        data = (TablePreviewData*)cs->lpCreateParams;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)data);
        ApplyThemeToWindow(hwnd);

        HDC hdc = GetDC(hwnd);
        int dpi = GetDeviceCaps(hdc, LOGPIXELSY);
        float scale = dpi / 96.0f;
        if (scale < 1.0f) scale = 1.0f;

        data->infoBarH = (int)(42 * scale);
        data->headerH = (int)(36 * scale);
        data->rowH = (int)(32 * scale);
        data->padX = (int)(12 * scale);

        // Compute gutter width based on digits in row count (adding margin for trailing grid rows)
        size_t rowDigits = std::to_wstring(data->table.rows.size() + 25).size();
        data->gutterW = (int)(((rowDigits < 3 ? 3 : rowDigits) * 10 + 26) * scale);

        int fTitleSize = -MulDiv(12, dpi, 72);
        int fHeaderSize = -MulDiv(10, dpi, 72);
        int fBodySize = -MulDiv(10, dpi, 72);
        int fSmallSize = -MulDiv(9, dpi, 72);

        data->fontTitle = CreateFontW(fTitleSize, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                      OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                      DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI Variable Display");
        data->fontHeader =
            CreateFontW(fHeaderSize, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                        CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI Variable Text");
        data->fontBody =
            CreateFontW(fBodySize, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                        CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
        data->fontGutter =
            CreateFontW(fSmallSize, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                        CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
        data->fontBadge =
            CreateFontW(fSmallSize, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                        CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");

        if (!data->fontTitle) data->fontTitle = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
        if (!data->fontHeader) data->fontHeader = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
        if (!data->fontBody) data->fontBody = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
        if (!data->fontGutter) data->fontGutter = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
        if (!data->fontBadge) data->fontBadge = (HFONT)GetStockObject(DEFAULT_GUI_FONT);

        int minColW = (int)(75 * scale);
        int maxColW = (int)(380 * scale);
        CalculateColumnWidths(hdc, data->fontHeader, data->fontBody, data->table, minColW, maxColW, data->padX);

        data->totalTableW = 0;
        for (int w : data->table.colWidths)
            data->totalTableW += w;
        data->totalContentH = (int)((data->table.rows.size() > 1 ? data->table.rows.size() - 1 : 0) * data->rowH);

        ReleaseDC(hwnd, hdc);
        UpdateScrollbars(hwnd, data);
        return 0;
    }

    case WM_THEMECHANGED:
    case WM_SETTINGCHANGE: {
        bool isDark = ShouldUseDarkMode();
        BOOL darkVal = isDark ? TRUE : FALSE;
        DwmSetWindowAttribute(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &darkVal, sizeof(darkVal));
        InvalidateRect(hwnd, nullptr, TRUE);
        return 0;
    }

    case WM_ERASEBKGND:
        return 1; // Handled in WM_PAINT

    case WM_SIZE: {
        UpdateScrollbars(hwnd, data);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }

    case WM_VSCROLL: {
        if (!data) return 0;
        RECT rc;
        GetClientRect(hwnd, &rc);
        int clientH = (int)(rc.bottom - rc.top);
        int pageH = (std::max)(1, clientH - data->infoBarH - data->headerH);
        int maxScroll = (std::max)(0, data->totalContentH - pageH);

        switch (LOWORD(wp)) {
        case SB_LINEUP:
            data->scrollY -= data->rowH;
            break;
        case SB_LINEDOWN:
            data->scrollY += data->rowH;
            break;
        case SB_PAGEUP:
            data->scrollY -= pageH;
            break;
        case SB_PAGEDOWN:
            data->scrollY += pageH;
            break;
        case SB_THUMBTRACK: {
            SCROLLINFO si{sizeof(si), SIF_TRACKPOS};
            GetScrollInfo(hwnd, SB_VERT, &si);
            data->scrollY = si.nTrackPos;
            break;
        }
        case SB_THUMBPOSITION: {
            data->scrollY = (int)(short)HIWORD(wp);
            break;
        }
        }
        data->scrollY = (std::clamp)(data->scrollY, 0, maxScroll);
        SetScrollPos(hwnd, SB_VERT, data->scrollY, TRUE);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }

    case WM_HSCROLL: {
        if (!data) return 0;
        RECT rc;
        GetClientRect(hwnd, &rc);
        int clientW = (int)(rc.right - rc.left);
        int pageW = (std::max)(1, clientW - data->gutterW);
        int maxScroll = (std::max)(0, data->totalTableW - pageW);

        switch (LOWORD(wp)) {
        case SB_LINELEFT:
            data->scrollX -= 40;
            break;
        case SB_LINERIGHT:
            data->scrollX += 40;
            break;
        case SB_PAGELEFT:
            data->scrollX -= pageW;
            break;
        case SB_PAGERIGHT:
            data->scrollX -= pageW;
            break;
        case SB_THUMBTRACK: {
            SCROLLINFO si{sizeof(si), SIF_TRACKPOS};
            GetScrollInfo(hwnd, SB_HORZ, &si);
            data->scrollX = si.nTrackPos;
            break;
        }
        case SB_THUMBPOSITION: {
            data->scrollX = (int)(short)HIWORD(wp);
            break;
        }
        }
        data->scrollX = (std::clamp)(data->scrollX, 0, maxScroll);
        SetScrollPos(hwnd, SB_HORZ, data->scrollX, TRUE);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }

    case WM_MOUSEWHEEL: {
        if (!data) return 0;
        short delta = GET_WHEEL_DELTA_WPARAM(wp);
        RECT rc;
        GetClientRect(hwnd, &rc);
        int clientW = (int)(rc.right - rc.left);
        int clientH = (int)(rc.bottom - rc.top);
        if (GetKeyState(VK_SHIFT) & 0x8000) {
            int pageW = (std::max)(1, clientW - data->gutterW);
            int maxScroll = (std::max)(0, data->totalTableW - pageW);
            data->scrollX -= (delta / WHEEL_DELTA) * 60;
            data->scrollX = (std::clamp)(data->scrollX, 0, maxScroll);
            SetScrollPos(hwnd, SB_HORZ, data->scrollX, TRUE);
        } else {
            int pageH = (std::max)(1, clientH - data->infoBarH - data->headerH);
            int maxScroll = (std::max)(0, data->totalContentH - pageH);
            data->scrollY -= (delta / WHEEL_DELTA) * (data->rowH * 3);
            data->scrollY = (std::clamp)(data->scrollY, 0, maxScroll);
            SetScrollPos(hwnd, SB_VERT, data->scrollY, TRUE);
        }
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }

    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        if (!data) {
            EndPaint(hwnd, &ps);
            return 0;
        }

        RECT rcClient;
        GetClientRect(hwnd, &rcClient);
        int clientW = rcClient.right - rcClient.left;
        int clientH = rcClient.bottom - rcClient.top;

        bool isDark = ShouldUseDarkMode();
        TableTheme th = GetTableTheme(isDark);

        HDC memDc = CreateCompatibleDC(hdc);
        HBITMAP memBmp = CreateCompatibleBitmap(hdc, clientW, clientH);
        HGDIOBJ oldBmp = SelectObject(memDc, memBmp);

        // Fill background
        HBRUSH bgBrush = CreateSolidBrush(th.bg);
        FillRect(memDc, &rcClient, bgBrush);
        DeleteObject(bgBrush);

        SetBkMode(memDc, TRANSPARENT);

        HPEN penInfoBorder = CreatePen(PS_SOLID, 1, th.infoBarBorder);
        HPEN penHeaderBottom = CreatePen(PS_SOLID, 1, th.headerBorderBottom);
        HPEN penHeaderGrid = CreatePen(PS_SOLID, 1, th.headerGridLine);
        HPEN penGutterRight = CreatePen(PS_SOLID, 1, th.gutterBorderRight);
        HPEN penCellGrid = CreatePen(PS_SOLID, 1, th.cellGridLine);

        // ==========================================
        // 1. TOP INFO BAR (Clean Windows Explorer Style)
        // ==========================================
        RECT rcInfoBar{0, 0, clientW, data->infoBarH};
        HBRUSH infoBrush = CreateSolidBrush(th.infoBarBg);
        FillRect(memDc, &rcInfoBar, infoBrush);
        DeleteObject(infoBrush);

        HGDIOBJ oldPen = SelectObject(memDc, penInfoBorder);
        MoveToEx(memDc, 0, data->infoBarH - 1, nullptr);
        LineTo(memDc, clientW, data->infoBarH - 1);

        // File Title & Metadata directly from left margin (natural Windows Explorer style)
        int textX = 16;
        SelectObject(memDc, data->fontTitle);
        SetTextColor(memDc, th.textPrimary);
        std::wstring titleText = data->table.fileName;
        SIZE titleSz{};
        GetTextExtentPoint32W(memDc, titleText.c_str(), (int)titleText.size(), &titleSz);
        RECT rcTitle{textX, 0, textX + titleSz.cx + 4, data->infoBarH};
        DrawTextW(memDc, titleText.c_str(), -1, &rcTitle, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        int metaX = textX + titleSz.cx + 14;
        if (metaX < clientW - 40) {
            SelectObject(memDc, data->fontGutter);
            SetTextColor(memDc, th.textSecondary);
            size_t totalDataRows = data->table.rows.size() > 1 ? data->table.rows.size() - 1 : data->table.rows.size();
            std::wstring szStr = FormatFileSizeString(data->table.fileSize);
            wchar_t statsBuf[128];
            swprintf_s(statsBuf, L"%zu columns, %zu rows  (%ls)", data->table.maxCols, totalDataRows, szStr.c_str());
            RECT rcStats{metaX, 0, clientW - 10, data->infoBarH};
            DrawTextW(memDc, statsBuf, -1, &rcStats, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        }

        // ==========================================
        // 2. DATA ROWS & CELLS (Only based on actual CSV row & column count)
        // ==========================================
        int tableTopY = data->infoBarH + data->headerH;
        int tableViewH = clientH - tableTopY;
        int tableViewW = clientW - data->gutterW;

        int tableRightX = data->gutterW - data->scrollX + data->totalTableW;
        int rowRightX = (std::min)(tableRightX, clientW);
        size_t totalRows = data->table.rows.size();
        int totalDataRows = totalRows > 1 ? (int)totalRows - 1 : (int)totalRows;
        int tableBottomY = tableTopY + totalDataRows * data->rowH - data->scrollY;

        if (tableViewH > 0 && tableViewW > 0) {
            HRGN dataRgn = CreateRectRgn(data->gutterW, tableTopY, clientW, clientH);
            SelectClipRgn(memDc, dataRgn);

            SelectObject(memDc, data->fontBody);

            int startRow = data->scrollY / data->rowH;
            int maxVisibleRows = (tableViewH / data->rowH) + 2;
            int endRow = (std::min)((int)data->table.rows.size(), startRow + maxVisibleRows);

            for (int r = (std::max)(1, startRow + 1); r < endRow; ++r) {
                int rowY = tableTopY + (r - 1) * data->rowH - data->scrollY;
                if (rowY + data->rowH < tableTopY) continue;
                if (rowY > clientH) break;

                // Row background (only up to rowRightX matching actual CSV columns)
                if (rowRightX > data->gutterW) {
                    COLORREF rowBg = (r % 2 == 1) ? th.rowBgOdd : th.rowBgEven;
                    RECT rcRowBg{data->gutterW, rowY, rowRightX, rowY + data->rowH};
                    HBRUSH rowBrush = CreateSolidBrush(rowBg);
                    FillRect(memDc, &rcRowBg, rowBrush);
                    DeleteObject(rowBrush);
                }

                // Cell dividers
                SelectObject(memDc, penCellGrid);

                int curX = data->gutterW - data->scrollX;
                for (size_t c = 0; c < data->table.maxCols; ++c) {
                    int cW = data->table.colWidths[c];
                    if (curX + cW > data->gutterW && curX < clientW) {
                        std::wstring cellText;
                        if (c < data->table.rows[r].size()) cellText = data->table.rows[r][c];

                        RECT rcCell{curX + data->padX, rowY, curX + cW - data->padX, rowY + data->rowH};
                        SetTextColor(memDc, th.textPrimary);
                        UINT dtFlags = (data->table.isNumericCol[c] ? DT_RIGHT : DT_LEFT) | DT_VCENTER | DT_SINGLELINE |
                                       DT_END_ELLIPSIS;
                        DrawTextW(memDc, cellText.c_str(), -1, &rcCell, dtFlags);

                        // Vertical cell divider
                        MoveToEx(memDc, curX + cW - 1, rowY, nullptr);
                        LineTo(memDc, curX + cW - 1, rowY + data->rowH);
                    }
                    curX += cW;
                }

                // Horizontal bottom row grid line (only up to rowRightX)
                if (rowRightX > data->gutterW) {
                    MoveToEx(memDc, data->gutterW, rowY + data->rowH - 1, nullptr);
                    LineTo(memDc, rowRightX, rowY + data->rowH - 1);
                }
            }

            SelectClipRgn(memDc, nullptr);
            DeleteObject(dataRgn);
        }

        // ==========================================
        // 3. STICKY COLUMN HEADER (Y = infoBarH)
        // ==========================================
        {
            HRGN headerRgn = CreateRectRgn(data->gutterW, data->infoBarH, clientW, tableTopY);
            SelectClipRgn(memDc, headerRgn);

            if (rowRightX > data->gutterW) {
                RECT rcHeaderBar{data->gutterW, data->infoBarH, rowRightX, tableTopY};
                HBRUSH headBrush = CreateSolidBrush(th.headerBg);
                FillRect(memDc, &rcHeaderBar, headBrush);
                DeleteObject(headBrush);
            }

            SelectObject(memDc, data->fontHeader);
            SetTextColor(memDc, th.textHeader);

            int curX = data->gutterW - data->scrollX;
            for (size_t c = 0; c < data->table.maxCols; ++c) {
                int cW = data->table.colWidths[c];
                if (curX + cW > data->gutterW && curX < clientW) {
                    std::wstring colTitle;
                    if (!data->table.rows.empty() && c < data->table.rows[0].size()) {
                        colTitle = data->table.rows[0][c];
                    } else {
                        if (c < 26)
                            colTitle.push_back((wchar_t)(L'A' + c));
                        else {
                            colTitle.push_back((wchar_t)(L'A' + (c / 26) - 1));
                            colTitle.push_back((wchar_t)(L'A' + (c % 26)));
                        }
                    }

                    RECT rcHeadCell{curX + data->padX, data->infoBarH, curX + cW - data->padX, tableTopY};
                    UINT dtFlags = (data->table.isNumericCol[c] ? DT_RIGHT : DT_LEFT) | DT_VCENTER | DT_SINGLELINE |
                                   DT_END_ELLIPSIS;
                    DrawTextW(memDc, colTitle.c_str(), -1, &rcHeadCell, dtFlags);

                    // Vertical header divider
                    SelectObject(memDc, penHeaderGrid);
                    MoveToEx(memDc, curX + cW - 1, data->infoBarH, nullptr);
                    LineTo(memDc, curX + cW - 1, tableTopY);
                }
                curX += cW;
            }

            // Bottom border line under header (only up to rowRightX)
            if (rowRightX > data->gutterW) {
                SelectObject(memDc, penHeaderBottom);
                MoveToEx(memDc, data->gutterW, tableTopY - 1, nullptr);
                LineTo(memDc, rowRightX, tableTopY - 1);
            }

            SelectClipRgn(memDc, nullptr);
            DeleteObject(headerRgn);
        }

        // ==========================================
        // 4. STICKY ROW GUTTER (Left column with 1, 2, 3...)
        // ==========================================
        {
            int gutterEndVisibleY = (std::min)(clientH, tableBottomY);
            if (gutterEndVisibleY > tableTopY) {
                HRGN gutterRgn = CreateRectRgn(0, tableTopY, data->gutterW, gutterEndVisibleY);
                SelectClipRgn(memDc, gutterRgn);

                RECT rcGutterBar{0, tableTopY, data->gutterW, gutterEndVisibleY};
                HBRUSH gutBrush = CreateSolidBrush(th.gutterBg);
                FillRect(memDc, &rcGutterBar, gutBrush);
                DeleteObject(gutBrush);

                SelectObject(memDc, data->fontGutter);
                SetTextColor(memDc, th.textSecondary);
                SelectObject(memDc, penCellGrid);

                int startRow = data->scrollY / data->rowH;
                int maxVisibleRows = (tableViewH / data->rowH) + 2;
                int endRow = (std::min)((int)data->table.rows.size(), startRow + maxVisibleRows);

                DWORD themeChoice = ReadCsvRegSetting(L"TableTheme", 0);
                for (int r = (std::max)(1, startRow + 1); r < endRow; ++r) {
                    int rowY = tableTopY + (r - 1) * data->rowH - data->scrollY;
                    if (rowY + data->rowH < tableTopY) continue;
                    if (rowY > clientH) break;

                    if (themeChoice == 0) {
                        COLORREF rowBg = (r % 2 == 1) ? th.rowBgOdd : th.rowBgEven;
                        RECT rcGutterRow{0, rowY, data->gutterW, rowY + data->rowH};
                        HBRUSH rowGutBrush = CreateSolidBrush(rowBg);
                        FillRect(memDc, &rcGutterRow, rowGutBrush);
                        DeleteObject(rowGutBrush);
                    }

                    wchar_t numBuf[32];
                    swprintf_s(numBuf, L"%d", r);
                    RECT rcNum{0, rowY, data->gutterW - 10, rowY + data->rowH};
                    SetBkMode(memDc, TRANSPARENT);
                    DrawTextW(memDc, numBuf, -1, &rcNum, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

                    // Horizontal bottom gutter line
                    SelectObject(memDc, penCellGrid);
                    MoveToEx(memDc, 0, rowY + data->rowH - 1, nullptr);
                    LineTo(memDc, data->gutterW, rowY + data->rowH - 1);
                }

                SelectClipRgn(memDc, nullptr);
                DeleteObject(gutterRgn);

                // Gutter vertical dividing line (only down to gutterEndVisibleY)
                SelectObject(memDc, penGutterRight);
                MoveToEx(memDc, data->gutterW - 1, tableTopY, nullptr);
                LineTo(memDc, data->gutterW - 1, gutterEndVisibleY);
            }
        }

        // ==========================================
        // 5. TOP-LEFT INTERSECTION CORNER (Sticky #)
        // ==========================================
        {
            RECT rcCorner{0, data->infoBarH, data->gutterW, tableTopY};
            HBRUSH corBrush = CreateSolidBrush(th.headerBg);
            FillRect(memDc, &rcCorner, corBrush);
            DeleteObject(corBrush);

            SelectObject(memDc, data->fontGutter);
            SetTextColor(memDc, th.textSecondary);
            RECT rcHash{0, data->infoBarH, data->gutterW - 10, tableTopY};
            DrawTextW(memDc, L"#", -1, &rcHash, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

            SelectObject(memDc, penGutterRight);
            MoveToEx(memDc, data->gutterW - 1, data->infoBarH, nullptr);
            LineTo(memDc, data->gutterW - 1, tableTopY);

            SelectObject(memDc, penHeaderBottom);
            MoveToEx(memDc, 0, tableTopY - 1, nullptr);
            LineTo(memDc, data->gutterW, tableTopY - 1);
        }

        // Blit to screen
        BitBlt(hdc, 0, 0, clientW, clientH, memDc, 0, 0, SRCCOPY);

        SelectObject(memDc, oldPen);
        DeleteObject(penInfoBorder);
        DeleteObject(penHeaderBottom);
        DeleteObject(penHeaderGrid);
        DeleteObject(penGutterRight);
        DeleteObject(penCellGrid);

        SelectObject(memDc, oldBmp);
        DeleteObject(memBmp);
        DeleteDC(memDc);

        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_NCDESTROY: {
        if (data) {
            if (data->fontTitle) DeleteObject(data->fontTitle);
            if (data->fontHeader) DeleteObject(data->fontHeader);
            if (data->fontBody) DeleteObject(data->fontBody);
            if (data->fontGutter) DeleteObject(data->fontGutter);
            if (data->fontBadge) DeleteObject(data->fontBadge);
            delete data;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    default:
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

static void RegisterTablePreviewClass() {
    static bool s_registered = false;
    if (s_registered) return;

    HINSTANCE hInst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{sizeof(wc)};
    if (!GetClassInfoExW(hInst, TABLE_PREVIEW_WINDOW_CLASS, &wc)) {
        wc.lpfnWndProc = TablePreviewWndProc;
        wc.hInstance = hInst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = TABLE_PREVIEW_WINDOW_CLASS;
        RegisterClassExW(&wc);
    }
    s_registered = true;
}

static HRESULT RenderTableCommonToWindow(TableData& table, HWND parentHwnd) {
    if (!IsWindow(parentHwnd)) return E_INVALIDARG;

    RegisterTablePreviewClass();

    RECT rc;
    GetClientRect(parentHwnd, &rc);

    TablePreviewData* data = new TablePreviewData();
    data->table = std::move(table);

    HWND child =
        CreateWindowExW(0, TABLE_PREVIEW_WINDOW_CLASS, L"",
                        WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | WS_CLIPCHILDREN | WS_VSCROLL | WS_HSCROLL, 0, 0,
                        rc.right - rc.left, rc.bottom - rc.top, parentHwnd, nullptr, GetModuleHandleW(nullptr), data);

    if (!child) {
        delete data;
        return E_FAIL;
    }

    ShowWindow(child, SW_SHOW);
    UpdateWindow(child);
    return S_OK;
}

// Fluent Table Card Thumbnail Generator (32-bit ARGB DIBSection)
static HRESULT RenderTableToBitmapInternal(const TableData& table, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!outBitmap) return E_POINTER;
    *outBitmap = nullptr;

    UINT w = (width == 0) ? 256 : width;
    UINT h = (height == 0) ? 256 : height;

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = (LONG)w;
    bmi.bmiHeader.biHeight = -(LONG)h; // Top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HDC screenDc = GetDC(nullptr);
    HBITMAP hDIB = CreateDIBSection(screenDc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screenDc);
    if (!hDIB || !bits) return E_FAIL;

    HDC memDc = CreateCompatibleDC(nullptr);
    HGDIOBJ oldBmp = SelectObject(memDc, hDIB);

    bool isDark = ShouldUseDarkMode();
    TableTheme th = GetTableTheme(isDark);

    // 1. Fill entire thumbnail canvas
    RECT rcCanvas{0, 0, (int)w, (int)h};
    HBRUSH bgBrush = CreateSolidBrush(th.bg);
    FillRect(memDc, &rcCanvas, bgBrush);
    DeleteObject(bgBrush);

    // 2. Rounded Table Card
    int margin = (int)(w * 0.04f);
    RECT rcCard{margin, margin, (int)w - margin, (int)h - margin};
    int cardW = rcCard.right - rcCard.left;
    int cardH = rcCard.bottom - rcCard.top;

    // Card background
    HBRUSH cardBrush = CreateSolidBrush(th.cardBg);
    HPEN cardBorderPen = CreatePen(PS_SOLID, 1, th.cellGridLine);
    HGDIOBJ oldPen = SelectObject(memDc, cardBorderPen);
    HGDIOBJ oldBrush = SelectObject(memDc, cardBrush);
    RoundRect(memDc, rcCard.left, rcCard.top, rcCard.right, rcCard.bottom, 12, 12);
    SelectObject(memDc, oldBrush);
    DeleteObject(cardBrush);

    // 3. Accent Top Header Bar
    int cardHeaderH = (int)(cardH * 0.16f);
    if (cardHeaderH < 28) cardHeaderH = 28;
    RECT rcCardHeader{rcCard.left, rcCard.top, rcCard.right, rcCard.top + cardHeaderH};

    HBRUSH barBrush = CreateSolidBrush(th.badgeBg);
    SelectObject(memDc, barBrush);
    HPEN nullPen = (HPEN)GetStockObject(NULL_PEN);
    SelectObject(memDc, nullPen);

    HRGN cardRgn = CreateRoundRectRgn(rcCard.left, rcCard.top, rcCard.right, rcCard.bottom, 12, 12);
    HRGN barRgn = CreateRectRgn(rcCardHeader.left, rcCardHeader.top, rcCardHeader.right, rcCardHeader.bottom);
    HRGN clipRgn = CreateRectRgn(0, 0, 0, 0);
    CombineRgn(clipRgn, cardRgn, barRgn, RGN_AND);
    FillRgn(memDc, clipRgn, barBrush);
    DeleteObject(clipRgn);
    DeleteObject(barRgn);
    DeleteObject(cardRgn);
    DeleteObject(barBrush);

    // Label on Header: e.g. "CSV SPREADSHEET" or "TSV TABLE"
    int fBadgeSize = -MulDiv(10, w, 256);
    HFONT fontBadge =
        CreateFontW(fBadgeSize, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                    CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    SelectObject(memDc, fontBadge);
    SetBkMode(memDc, TRANSPARENT);
    SetTextColor(memDc, RGB(255, 255, 255));

    std::wstring badgeStr = table.formatType + L" SPREADSHEET";
    RECT rcBadgeText{rcCardHeader.left + 12, rcCardHeader.top, rcCardHeader.right - 12, rcCardHeader.bottom};
    DrawTextW(memDc, badgeStr.c_str(), -1, &rcBadgeText, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    // 4. Column Headers
    int fHeadSize = -MulDiv(8, w, 256);
    int fBodySize = -MulDiv(7, w, 256);
    HFONT fontHead =
        CreateFontW(fHeadSize, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                    CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    HFONT fontBody =
        CreateFontW(fBodySize, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                    CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");

    int tblY = rcCardHeader.bottom;
    int headH = (int)(cardH * 0.12f);
    RECT rcHeadRow{rcCard.left + 1, tblY, rcCard.right - 1, tblY + headH};
    HBRUSH headRowBrush = CreateSolidBrush(th.headerBg);
    FillRect(memDc, &rcHeadRow, headRowBrush);
    DeleteObject(headRowBrush);

    // Divide columns across card width
    size_t displayCols = (std::min)(table.maxCols, (size_t)5);
    if (displayCols == 0) displayCols = 1;
    int colWidth = (cardW - 2) / (int)displayCols;

    SelectObject(memDc, fontHead);
    SetTextColor(memDc, th.textHeader);
    SelectObject(memDc, cardBorderPen);

    for (size_t c = 0; c < displayCols; ++c) {
        int cx = rcCard.left + 1 + (int)c * colWidth;
        std::wstring colTitle;
        if (!table.rows.empty() && c < table.rows[0].size()) {
            colTitle = table.rows[0][c];
        } else {
            colTitle.push_back((wchar_t)(L'A' + c));
        }
        RECT rcCell{cx + 6, tblY, cx + colWidth - 6, tblY + headH};
        UINT dtFlags = (table.isNumericCol[c] ? DT_RIGHT : DT_LEFT) | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS;
        DrawTextW(memDc, colTitle.c_str(), -1, &rcCell, dtFlags);

        if (c > 0) {
            MoveToEx(memDc, cx, tblY, nullptr);
            LineTo(memDc, cx, rcCard.bottom - 1);
        }
    }

    MoveToEx(memDc, rcCard.left + 1, tblY + headH, nullptr);
    LineTo(memDc, rcCard.right - 1, tblY + headH);

    // 5. Data Rows
    int rowY = tblY + headH;
    int dataRowH = (int)(cardH * 0.09f);
    if (dataRowH < 16) dataRowH = 16;
    SelectObject(memDc, fontBody);
    SetTextColor(memDc, th.textPrimary);

    size_t maxDisplayRows = (size_t)((rcCard.bottom - rowY) / dataRowH);
    for (size_t r = 1; r < table.rows.size() && r <= maxDisplayRows; ++r) {
        if (rowY + dataRowH > rcCard.bottom - 4) break;

        COLORREF rowBg = (r % 2 == 1) ? th.rowBgOdd : th.rowBgEven;
        RECT rcRowBg{rcCard.left + 1, rowY, rcCard.right - 1, rowY + dataRowH};
        HBRUSH rBrush = CreateSolidBrush(rowBg);
        FillRect(memDc, &rcRowBg, rBrush);
        DeleteObject(rBrush);

        for (size_t c = 0; c < displayCols; ++c) {
            int cx = rcCard.left + 1 + (int)c * colWidth;
            std::wstring cellText;
            if (c < table.rows[r].size()) cellText = table.rows[r][c];

            RECT rcCell{cx + 6, rowY, cx + colWidth - 6, rowY + dataRowH};
            UINT dtFlags = (table.isNumericCol[c] ? DT_RIGHT : DT_LEFT) | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS;
            DrawTextW(memDc, cellText.c_str(), -1, &rcCell, dtFlags);
        }

        MoveToEx(memDc, rcCard.left + 1, rowY + dataRowH, nullptr);
        LineTo(memDc, rcCard.right - 1, rowY + dataRowH);

        rowY += dataRowH;
    }

    // Outer card border
    HBRUSH nullBrush = (HBRUSH)GetStockObject(NULL_BRUSH);
    SelectObject(memDc, nullBrush);
    SelectObject(memDc, cardBorderPen);
    RoundRect(memDc, rcCard.left, rcCard.top, rcCard.right, rcCard.bottom, 12, 12);

    // Ensure 32-bit ARGB alpha is 0xFF (fully opaque)
    uint8_t* pBits = (uint8_t*)bits;
    size_t totalPixels = (size_t)w * (size_t)h;
    for (size_t i = 0; i < totalPixels; ++i) {
        pBits[i * 4 + 3] = 0xFF;
    }

    SelectObject(memDc, oldPen);
    SelectObject(memDc, oldBmp);
    DeleteObject(cardBorderPen);
    DeleteObject(fontBadge);
    DeleteObject(fontHead);
    DeleteObject(fontBody);
    DeleteDC(memDc);

    *outBitmap = hDIB;
    return S_OK;
}

} // namespace

// ==========================================
// Public API Implementations
// ==========================================

HRESULT RenderCsvStreamToWindow(IStream* stream, HWND parentHwnd) {
    if (!stream || !IsWindow(parentHwnd)) return E_INVALIDARG;
    std::vector<uint8_t> data;
    if (!ReadStreamBytes(stream, data)) return E_FAIL;
    std::wstring text = DecodeToWString(data.data(), data.size());
    if (text.empty()) return E_FAIL;

    TableData table;
    table.formatType = L"CSV";
    table.fileSize = data.size();
    table.fileName = L"Table.csv";

    STATSTG stat{};
    if (SUCCEEDED(stream->Stat(&stat, STATFLAG_DEFAULT)) && stat.pwcsName) {
        LPCWSTR slash = wcsrchr(stat.pwcsName, L'\\');
        table.fileName = slash ? (slash + 1) : stat.pwcsName;
        CoTaskMemFree(stat.pwcsName);
    }

    ParseTable(text, L',', table);
    return RenderTableCommonToWindow(table, parentHwnd);
}

HRESULT RenderCsvToWindow(LPCWSTR filePath, HWND parentHwnd) {
    if (!filePath || !IsWindow(parentHwnd)) return E_INVALIDARG;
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

    std::wstring text = DecodeToWString(data.data(), data.size());
    if (text.empty()) return E_FAIL;

    TableData table;
    table.formatType = L"CSV";
    table.fileSize = data.size();
    LPCWSTR slash = wcsrchr(filePath, L'\\');
    table.fileName = slash ? (slash + 1) : filePath;

    ParseTable(text, L',', table);
    return RenderTableCommonToWindow(table, parentHwnd);
}

HRESULT RenderTsvStreamToWindow(IStream* stream, HWND parentHwnd) {
    if (!stream || !IsWindow(parentHwnd)) return E_INVALIDARG;
    std::vector<uint8_t> data;
    if (!ReadStreamBytes(stream, data)) return E_FAIL;
    std::wstring text = DecodeToWString(data.data(), data.size());
    if (text.empty()) return E_FAIL;

    TableData table;
    table.formatType = L"TSV";
    table.fileSize = data.size();
    table.fileName = L"Table.tsv";

    STATSTG stat{};
    if (SUCCEEDED(stream->Stat(&stat, STATFLAG_DEFAULT)) && stat.pwcsName) {
        LPCWSTR slash = wcsrchr(stat.pwcsName, L'\\');
        table.fileName = slash ? (slash + 1) : stat.pwcsName;
        CoTaskMemFree(stat.pwcsName);
    }

    ParseTable(text, L'\t', table);
    return RenderTableCommonToWindow(table, parentHwnd);
}

HRESULT RenderTsvToWindow(LPCWSTR filePath, HWND parentHwnd) {
    if (!filePath || !IsWindow(parentHwnd)) return E_INVALIDARG;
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

    std::wstring text = DecodeToWString(data.data(), data.size());
    if (text.empty()) return E_FAIL;

    TableData table;
    table.formatType = L"TSV";
    table.fileSize = data.size();
    LPCWSTR slash = wcsrchr(filePath, L'\\');
    table.fileName = slash ? (slash + 1) : filePath;

    ParseTable(text, L'\t', table);
    return RenderTableCommonToWindow(table, parentHwnd);
}

HRESULT RenderCsvStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!stream || !outBitmap) return E_INVALIDARG;
    std::vector<uint8_t> data;
    if (!ReadStreamBytes(stream, data)) return E_FAIL;
    std::wstring text = DecodeToWString(data.data(), data.size());
    if (text.empty()) return E_FAIL;

    TableData table;
    table.formatType = L"CSV";
    table.fileSize = data.size();
    ParseTable(text, L',', table);
    return RenderTableToBitmapInternal(table, width, height, outBitmap);
}

HRESULT RenderCsvToBitmap(LPCWSTR filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!filePath || !outBitmap) return E_INVALIDARG;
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

    std::wstring text = DecodeToWString(data.data(), data.size());
    if (text.empty()) return E_FAIL;

    TableData table;
    table.formatType = L"CSV";
    table.fileSize = data.size();
    ParseTable(text, L',', table);
    return RenderTableToBitmapInternal(table, width, height, outBitmap);
}

HRESULT RenderTsvStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!stream || !outBitmap) return E_INVALIDARG;
    std::vector<uint8_t> data;
    if (!ReadStreamBytes(stream, data)) return E_FAIL;
    std::wstring text = DecodeToWString(data.data(), data.size());
    if (text.empty()) return E_FAIL;

    TableData table;
    table.formatType = L"TSV";
    table.fileSize = data.size();
    ParseTable(text, L'\t', table);
    return RenderTableToBitmapInternal(table, width, height, outBitmap);
}

HRESULT RenderTsvToBitmap(LPCWSTR filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!filePath || !outBitmap) return E_INVALIDARG;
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

    std::wstring text = DecodeToWString(data.data(), data.size());
    if (text.empty()) return E_FAIL;

    TableData table;
    table.formatType = L"TSV";
    table.fileSize = data.size();
    ParseTable(text, L'\t', table);
    return RenderTableToBitmapInternal(table, width, height, outBitmap);
}

} // namespace ShellThumbs
