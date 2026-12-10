// SPDX-License-Identifier: MIT
#pragma once

#include <windows.h>
#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>

namespace ShellThumbs::App {

/// Converts a UTF-16 wide string to UTF-8. Returns an empty string on empty input or conversion failure.
inline std::string Utf8FromWide(std::wstring_view w) {
    if (w.empty()) return {};
    int size = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (size <= 0) return {};
    std::string out(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), size, nullptr, nullptr);
    return out;
}

/// Converts a UTF-8 string to UTF-16 wide string. Returns an empty string on empty input or conversion failure.
inline std::wstring WideFromUtf8(std::string_view s) {
    if (s.empty()) return {};
    int size = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (size <= 0) return {};
    std::wstring out(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), size);
    return out;
}

/// Returns an ASCII-lowercased copy of `s` for case-insensitive search matching.
inline std::string StringToLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

} // namespace ShellThumbs::App
