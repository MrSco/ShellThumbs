// SPDX-License-Identifier: MIT
// MarkdownTheme.h: Light, dark, and GitHub-style color/typography tokens for MarkdownRender.
#pragma once

#include <d2d1.h>

struct MarkdownTheme {
    bool isDark{true};
    COLORREF bg{RGB(25, 25, 25)};
    COLORREF textPrimary{RGB(243, 243, 243)};
    COLORREF textSecondary{RGB(180, 180, 180)};
    COLORREF border{RGB(48, 48, 48)};
    COLORREF accent{RGB(96, 205, 255)};
    COLORREF link{RGB(88, 166, 255)};
    COLORREF inlineCodeBg{RGB(38, 44, 52)};
    COLORREF inlineCodeBorder{RGB(60, 66, 75)};
    COLORREF inlineCodeText{RGB(230, 237, 243)};
    COLORREF kbdBg{RGB(45, 45, 45)};
    COLORREF kbdBorder{RGB(70, 70, 70)};
    COLORREF kbdText{RGB(220, 220, 220)};
    COLORREF codeBg{RGB(20, 20, 20)};
    COLORREF codeBorder{RGB(45, 45, 45)};
    COLORREF tableHeaderBg{RGB(32, 32, 32)};
    COLORREF tableRowAltBg{RGB(28, 28, 28)};
    COLORREF tableBorder{RGB(52, 52, 52)};
    COLORREF blockquoteBg{RGB(30, 30, 30)};
    COLORREF blockquoteBar{RGB(96, 205, 255)};
    COLORREF hrLine{RGB(48, 48, 48)};
    COLORREF checkboxBorder{RGB(120, 120, 120)};

    D2D1_COLOR_F bgD2D{};
    D2D1_COLOR_F textPrimaryD2D{};
    D2D1_COLOR_F textSecondaryD2D{};
    D2D1_COLOR_F borderD2D{};
    D2D1_COLOR_F accentD2D{};
    D2D1_COLOR_F linkD2D{};
    D2D1_COLOR_F inlineCodeBgD2D{};
    D2D1_COLOR_F inlineCodeBorderD2D{};
    D2D1_COLOR_F inlineCodeTextD2D{};
    D2D1_COLOR_F kbdBgD2D{};
    D2D1_COLOR_F kbdBorderD2D{};
    D2D1_COLOR_F kbdTextD2D{};
    D2D1_COLOR_F codeBgD2D{};
    D2D1_COLOR_F codeBorderD2D{};
    D2D1_COLOR_F tableHeaderBgD2D{};
    D2D1_COLOR_F tableRowAltBgD2D{};
    D2D1_COLOR_F tableBorderD2D{};
    D2D1_COLOR_F blockquoteBgD2D{};
    D2D1_COLOR_F blockquoteBarD2D{};
    D2D1_COLOR_F hrLineD2D{};
};

static inline D2D1_COLOR_F ColorRefToD2D(COLORREF c, float a = 1.0f) {
    return D2D1::ColorF(GetRValue(c) / 255.0f, GetGValue(c) / 255.0f, GetBValue(c) / 255.0f, a);
}

static bool IsSystemDarkMode() {
    HKEY hKey;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", 0,
                      KEY_READ, &hKey) == ERROR_SUCCESS) {
        DWORD value = 1;
        DWORD size = sizeof(value);
        RegQueryValueExW(hKey, L"AppsUseLightTheme", nullptr, nullptr, (LPBYTE)&value, &size);
        RegCloseKey(hKey);
        return value == 0;
    }
    return true;
}

static COLORREF GetSystemAccentColor(bool dark) {
    HKEY hKey;
    // Primary source: AccentPalette from Explorer\Accent
    // Follows Windows Fluent Design & libwinui theme specifications:
    // Windows stores an 8-color tonal ramp in AccentPalette:
    //   Index 0 (bytes  0.. 2): AccentLight3
    //   Index 1 (bytes  4.. 6): AccentLight2 (WinUI dark theme accent fill & interactive link color)
    //   Index 2 (bytes  8..10): AccentLight1
    //   Index 3 (bytes 12..14): Accent (Base system accent chosen in Windows Settings)
    //   Index 4 (bytes 16..18): AccentDark1  (WinUI light theme accent fill)
    //   Index 5 (bytes 20..22): AccentDark2  (WinUI light theme interactive link color)
    //   Index 6 (bytes 24..26): AccentDark3
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Accent", 0, KEY_READ,
                      &hKey) == ERROR_SUCCESS) {
        BYTE palette[32]{};
        DWORD size = sizeof(palette);
        if (RegQueryValueExW(hKey, L"AccentPalette", nullptr, nullptr, palette, &size) == ERROR_SUCCESS && size >= 20) {
            RegCloseKey(hKey);
            int idx = dark ? 1 : 4;
            BYTE r = palette[idx * 4];
            BYTE g = palette[idx * 4 + 1];
            BYTE b = palette[idx * 4 + 2];
            return RGB(r, g, b);
        }
        RegCloseKey(hKey);
    }

    // Secondary source: DWM ColorizationColor or AccentColor with libwinui lerp ramp fallback
    COLORREF baseColor = RGB(0, 120, 212);
    bool foundBase = false;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\DWM", 0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        DWORD value = 0;
        DWORD size = sizeof(value);
        if (RegQueryValueExW(hKey, L"AccentColor", nullptr, nullptr, (LPBYTE)&value, &size) == ERROR_SUCCESS) {
            BYTE r = (BYTE)(value & 0xFF);
            BYTE g = (BYTE)((value >> 8) & 0xFF);
            BYTE b = (BYTE)((value >> 16) & 0xFF);
            baseColor = RGB(r, g, b);
            foundBase = true;
        } else if (RegQueryValueExW(hKey, L"ColorizationColor", nullptr, nullptr, (LPBYTE)&value, &size) ==
                   ERROR_SUCCESS) {
            BYTE r = (BYTE)((value >> 16) & 0xFF);
            BYTE g = (BYTE)((value >> 8) & 0xFF);
            BYTE b = (BYTE)(value & 0xFF);
            baseColor = RGB(r, g, b);
            foundBase = true;
        }
        RegCloseKey(hKey);
    }

    if (foundBase) {
        // Fallback approximation matching libwinui:
        // dark uses Light2 (lerp with white 30%), light uses Dark1 (lerp with black 15%)
        BYTE r = GetRValue(baseColor);
        BYTE g = GetGValue(baseColor);
        BYTE b = GetBValue(baseColor);
        if (dark) {
            r = (BYTE)(r + (255 - r) * 0.30f);
            g = (BYTE)(g + (255 - g) * 0.30f);
            b = (BYTE)(b + (255 - b) * 0.30f);
        } else {
            r = (BYTE)(r * 0.85f);
            g = (BYTE)(g * 0.85f);
            b = (BYTE)(b * 0.85f);
        }
        return RGB(r, g, b);
    }

    return dark ? RGB(96, 205, 255) : RGB(0, 103, 192);
}

static DWORD ReadMarkdownRegSetting(const wchar_t* name, DWORD defVal) {
    HKEY hKey = nullptr;
    DWORD val = defVal;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\ShellThumbs\\Settings", 0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        DWORD cb = sizeof(val);
        RegQueryValueExW(hKey, name, nullptr, nullptr, (LPBYTE)&val, &cb);
        RegCloseKey(hKey);
    }
    return val;
}

static MarkdownTheme GetMarkdownTheme(bool dark) {
    MarkdownTheme th;
    { // System Adaptive (Default)
        th.isDark = dark;
        COLORREF accent = GetSystemAccentColor(dark);

        if (dark) {
            th.bg = RGB(25, 25, 25);
            th.textPrimary = RGB(243, 243, 243);
            th.textSecondary = RGB(170, 170, 170);
            th.border = RGB(52, 52, 52);
            th.accent = accent;
            th.link = accent;
            th.inlineCodeBg = RGB(36, 36, 36);
            th.inlineCodeBorder = RGB(52, 52, 52);
            th.inlineCodeText = RGB(225, 225, 225);
            th.kbdBg = RGB(36, 36, 36);
            th.kbdBorder = RGB(52, 52, 52);
            th.kbdText = RGB(225, 225, 225);
            th.codeBg = RGB(34, 34, 34);
            th.codeBorder = RGB(52, 52, 52);
            th.tableHeaderBg = th.bg;
            th.tableRowAltBg = RGB(28, 28, 28); // Matches CsvRender rowBgOdd (#1C1C1C)
            th.tableBorder = RGB(52, 52, 52);   // Matches CsvRender headerBorderBottom (#343434)
            th.blockquoteBg = RGB(30, 30, 30);
            th.blockquoteBar = accent;
            th.hrLine = RGB(52, 52, 52);
            th.checkboxBorder = RGB(52, 52, 52);
        } else {
            th.bg = RGB(255, 255, 255);
            th.textPrimary = RGB(26, 26, 26);
            th.textSecondary = RGB(94, 94, 94);
            th.border = RGB(218, 218, 218);
            th.accent = accent;
            th.link = accent;
            th.inlineCodeBg = RGB(242, 242, 242);
            th.inlineCodeBorder = RGB(218, 218, 218);
            th.inlineCodeText = RGB(30, 30, 30);
            th.kbdBg = RGB(242, 242, 242);
            th.kbdBorder = RGB(218, 218, 218);
            th.kbdText = RGB(30, 30, 30);
            th.codeBg = RGB(246, 246, 246);
            th.codeBorder = RGB(218, 218, 218);
            th.tableHeaderBg = th.bg;
            th.tableRowAltBg = RGB(250, 250, 250); // Matches CsvRender rowBgOdd (#FAFAFA)
            th.tableBorder = RGB(218, 218, 218);   // Matches CsvRender headerBorderBottom (#DADADA)
            th.blockquoteBg = RGB(248, 248, 248);
            th.blockquoteBar = accent;
            th.hrLine = RGB(218, 218, 218);
            th.checkboxBorder = RGB(218, 218, 218);
        }
    }

    th.bgD2D = ColorRefToD2D(th.bg);
    th.textPrimaryD2D = ColorRefToD2D(th.textPrimary);
    th.textSecondaryD2D = ColorRefToD2D(th.textSecondary);
    th.borderD2D = ColorRefToD2D(th.border);
    th.accentD2D = ColorRefToD2D(th.accent);
    th.linkD2D = ColorRefToD2D(th.link);
    th.inlineCodeBgD2D = ColorRefToD2D(th.inlineCodeBg);
    th.inlineCodeBorderD2D = ColorRefToD2D(th.inlineCodeBorder);
    th.inlineCodeTextD2D = ColorRefToD2D(th.inlineCodeText);
    th.kbdBgD2D = ColorRefToD2D(th.kbdBg);
    th.kbdBorderD2D = ColorRefToD2D(th.kbdBorder);
    th.kbdTextD2D = ColorRefToD2D(th.kbdText);
    th.codeBgD2D = ColorRefToD2D(th.codeBg);
    th.codeBorderD2D = ColorRefToD2D(th.codeBorder);
    th.tableHeaderBgD2D = ColorRefToD2D(th.tableHeaderBg);
    th.tableRowAltBgD2D = ColorRefToD2D(th.tableRowAltBg);
    th.tableBorderD2D = ColorRefToD2D(th.tableBorder);
    th.blockquoteBgD2D = ColorRefToD2D(th.blockquoteBg);
    th.blockquoteBarD2D = ColorRefToD2D(th.blockquoteBar);
    th.hrLineD2D = ColorRefToD2D(th.hrLine);
    return th;
}

static void ApplyThemeToWindow(HWND hwnd) {
    BOOL dark = IsSystemDarkMode();
    DwmSetWindowAttribute(hwnd, 20, &dark, sizeof(dark)); // DWMWA_USE_IMMERSIVE_DARK_MODE
    SetWindowTheme(hwnd, dark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
}
