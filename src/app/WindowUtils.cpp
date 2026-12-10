// SPDX-License-Identifier: MIT
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include "WindowUtils.hpp"

#include <algorithm>
#include <shellscalingapi.h>

namespace ShellThumbs::App {
namespace {

/// Holds a monitor handle and its usable work area rectangle in physical pixels.
struct MonitorWorkArea {
    HMONITOR monitor = nullptr;
    RECT work{};
};

/// Resolves the monitor and work area for `hRelative` (or the cursor's monitor if `hRelative` is null/invalid).
MonitorWorkArea GetMonitorWorkArea(HWND hRelative) {
    MonitorWorkArea out;
    if (hRelative && IsWindow(hRelative)) {
        out.monitor = MonitorFromWindow(hRelative, MONITOR_DEFAULTTONEAREST);
    } else {
        POINT pt{};
        GetCursorPos(&pt);
        out.monitor = MonitorFromPoint(pt, MONITOR_DEFAULTTOPRIMARY);
    }

    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(out.monitor, &mi)) {
        out.work = mi.rcWork;
    } else {
        out.work = RECT{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    }
    return out;
}

} // namespace

ui::Point CalculateCenteredDips(float width_dips, float height_dips, HWND hRelative) {
    const MonitorWorkArea area = GetMonitorWorkArea(hRelative);

    UINT dpiX = 96;
    UINT dpiY = 96;
    if (FAILED(GetDpiForMonitor(area.monitor, MDT_EFFECTIVE_DPI, &dpiX, &dpiY))) {
        dpiX = GetDpiForSystem();
        dpiY = dpiX;
    }

    const float scaleX = (dpiX > 0) ? (static_cast<float>(dpiX) / 96.0f) : 1.0f;
    const float scaleY = (dpiY > 0) ? (static_cast<float>(dpiY) / 96.0f) : 1.0f;

    const float work_x_dips = static_cast<float>(area.work.left) / scaleX;
    const float work_y_dips = static_cast<float>(area.work.top) / scaleY;
    const float work_w_dips = static_cast<float>(area.work.right - area.work.left) / scaleX;
    const float work_h_dips = static_cast<float>(area.work.bottom - area.work.top) / scaleY;

    const float x_dips = work_x_dips + std::max(0.0f, (work_w_dips - width_dips) * 0.5f);
    const float y_dips = work_y_dips + std::max(0.0f, (work_h_dips - height_dips) * 0.5f);

    return ui::Point{x_dips, y_dips};
}

} // namespace ShellThumbs::App
