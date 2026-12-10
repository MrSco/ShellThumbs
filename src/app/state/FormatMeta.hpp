// SPDX-License-Identifier: MIT
#pragma once

#include <winui/winui.hpp>
#include <string>

namespace ShellThumbs::App {

/// Display metadata (name, description, and Fluent glyph) for a registered format extension.
struct FormatMeta {
    std::string displayName;
    std::string description;
    ui::IconGlyph icon;
};

/// Returns a Segoe Fluent Icons glyph with consistent sizing.
inline ui::IconGlyph MakeFluentGlyph(char32_t code, float size = 18.0f) {
    return ui::IconGlyph{code, "Segoe Fluent Icons", size};
}

/// Looks up display metadata for `ext` (e.g. L".svg"), falling back to `defaultName`.
FormatMeta GetFormatMeta(const std::wstring& ext, const std::wstring& defaultName);

} // namespace ShellThumbs::App
