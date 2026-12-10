// SPDX-License-Identifier: MIT
// Localization.hpp: Embedded JSON locale string table loader and lookup helpers.
#pragma once

#include <cstddef>
#include <format>
#include <string>
#include <string_view>

namespace ShellThumbs::App {

/// Lightweight localization service backed by embedded JSON locale resources (`RCDATA`).
class Loc {
  public:
    /// Loads the active locale from the embedded `RCDATA 200` (`en-US.json`) resource.
    static bool Initialize();

    /// Parses a UTF-8 JSON object (`{"key": "value"}`) into the active string table.
    static bool LoadFromJson(std::string_view jsonUtf8);

    /// Clears all loaded translations (primarily for unit tests).
    static void Clear();

    /// Returns the number of loaded translation keys.
    static std::size_t Count();

    /// Looks up a UTF-8 translation by `key`, returning `fallback` if not found.
    static std::string Tr(std::string_view key, std::string_view fallback);

    /// Looks up a UTF-16 translation by `key`, returning `fallback` if not found.
    static std::wstring TrW(std::string_view key, std::wstring_view fallback);

    /// Formats a localized pattern string with `std::vformat`, falling back on missing key or format error.
    template <typename... Args>
    static std::string Fmt(std::string_view key, std::string_view fallback, Args&&... args) {
        std::string pattern = Tr(key, fallback);
        try {
            return std::vformat(pattern, std::make_format_args(args...));
        } catch (...) {
            try {
                return std::vformat(fallback, std::make_format_args(args...));
            } catch (...) {
                return std::string(fallback);
            }
        }
    }
};

} // namespace ShellThumbs::App
