// SPDX-License-Identifier: MIT
#pragma once

#include <windows.h>
#include <winui/winui.hpp>

namespace ShellThumbs::App {

/// Computes the centered DIPs position for a window of size `(width_dips, height_dips)` on the monitor of `hRelative`.
ui::Point CalculateCenteredDips(float width_dips, float height_dips, HWND hRelative = nullptr);

} // namespace ShellThumbs::App
