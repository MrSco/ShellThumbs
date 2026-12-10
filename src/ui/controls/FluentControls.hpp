// SPDX-License-Identifier: MIT
// FluentControls.hpp: Shared Fluent UI helpers, geometry utilities, and custom control umbrella.
#pragma once

#include <winui/winui.hpp>
#include <string>
#include <vector>
#include <functional>
#include <memory>
#include <algorithm>
#include <cmath>
#include "Localization.hpp"

namespace ui {

/// Builds a Windows 11 Settings-style toggle row with localized `"On"` / `"Off"` state label.
inline Spec FluentToggle(Property<bool>& prop, std::function<void(bool)> on_changed) {
    return HorizontalStack{
        .spacing = 10.0f,
        .child_alignment = Alignment::Center,
        .vertical_alignment = Alignment::Center,
        .content =
            {
                Text{
                    .text = ui::bind(prop,
                                     [](bool on) {
                                         return on ? ShellThumbs::App::Loc::Tr("common.on", "On")
                                                   : ShellThumbs::App::Loc::Tr("common.off", "Off");
                                     }),
                    .foreground = [](const Theme& t) { return t.colors().text_secondary; },
                    .vertical_alignment = Alignment::Center,
                },
                ToggleSwitch{
                    .checked = prop,
                    .checked_text = "",
                    .unchecked_text = "",
                    .width = 40.0f,
                    .height = 20.0f,
                    .vertical_alignment = Alignment::Center,
                    .on_checked_changed = std::move(on_changed),
                },
            },
    };
}

/// Builds the standard non-scrollable Title + scrollable content page shell (full-width Scroll, content `max_width =
/// 1200`).
inline Spec BuildSettingsPageShell(std::string title, SpecList sections) {
    return Grid{
        .columns = {GridLength::fraction(1.0f)},
        .rows = {GridLength::auto_(), GridLength::fraction(1.0f)},
        .horizontal_alignment = Alignment::Stretch,
        .content =
            {
                Cell{.row = 0,
                     .content =
                         VerticalStack{
                             .spacing = 0.0f,
                             .margin = Edges{.left = 36.0f, .top = 36.0f, .right = 36.0f, .bottom = 16.0f},
                             .max_width = 1200.0f,
                             .horizontal_alignment = Alignment::Stretch,
                             .content =
                                 {
                                     Text{
                                         .text = std::move(title),
                                         .role = TextRole::Title,
                                     },
                                 },
                         }},
                Cell{.row = 1,
                     .content =
                         Scroll{
                             .content =
                                 VerticalStack{
                                     .spacing = 0.0f,
                                     .margin = Edges{.left = 36.0f, .top = 0.0f, .right = 36.0f, .bottom = 36.0f},
                                     .max_width = 1200.0f,
                                     .horizontal_alignment = Alignment::Stretch,
                                     .content = std::move(sections),
                                 },
                         }},
            },
    };
}

/// Builds a full-width informational InfoBar prompting to restart Explorer with a right-aligned action button.
inline Spec MakeRestartExplorerInfoBar(std::string message, std::function<void()> on_restart) {
    return InfoBar{
        .title = ShellThumbs::App::Loc::Tr("common.infobar.restart_title", "Restart Explorer to see changes"),
        .message = std::move(message),
        .is_open = true,
        .severity = InfoBarSeverity::Informational,
        .closable = false,
        .margin = Edges{.top = 20.0f},
        .horizontal_alignment = Alignment::Stretch,
        .action_button_content =
            Button{
                .variant = ButtonVariant::Accent,
                .padding = Symmetric{.horizontal = 12.0f, .vertical = 0.0f},
                .height = 30.0f,
                .horizontal_alignment = Alignment::Trailing,
                .on_click = std::move(on_restart),
                .content = Text{.text = ShellThumbs::App::Loc::Tr("common.restart_explorer", "Restart Explorer")},
            },
    };
}

// ---------------------------------------------------------------------------
// Helper geometry functions for Community Toolkit partial rounded rects
// ---------------------------------------------------------------------------
inline Rect overhang(const Rect& rect, float radius, bool round_top, bool round_bottom) {
    const float top = round_top ? rect.top() : rect.top() - radius;
    const float bottom = round_bottom ? rect.bottom() : rect.bottom() + radius;
    return Rect{rect.left(), top, rect.width, bottom - top};
}

inline void fill_partial_rounded_rect(Renderer& r, const Rect& rect, float radius, const Color& color, bool round_top,
                                      bool round_bottom) {
    if (radius <= 0.0f || (round_top && round_bottom)) {
        r.fill_rounded_rect(rect, radius, color);
        return;
    }
    r.push_clip(rect);
    r.fill_rounded_rect(overhang(rect, radius, round_top, round_bottom), radius, color);
    r.pop_clip();
}

inline void stroke_partial_rounded_rect(Renderer& r, const Rect& rect, float radius, const Color& color, float width,
                                        bool round_top, bool round_bottom) {
    if (radius <= 0.0f || (round_top && round_bottom)) {
        stroke_rounded_rect_inside(r, rect, radius, color, width);
        return;
    }
    const float half = width * 0.5f;
    r.push_clip(rect);
    r.stroke_rounded_rect(
        overhang(rect.inset(Thickness{half}), (std::max)(0.0f, radius - half), round_top, round_bottom),
        (std::max)(0.0f, radius - half), color, width);
    r.pop_clip();
}

} // namespace ui

#include "SettingsCard.hpp"
#include "SettingsExpander.hpp"
#include "Segmented.hpp"
