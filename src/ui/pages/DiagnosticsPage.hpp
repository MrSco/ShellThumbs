// SPDX-License-Identifier: MIT
#pragma once
#include "AppState.hpp"

namespace ShellThumbs::App {
ui::Spec BuildDiagnosticsPage(AppState& state);
void RunDiagnosticsFileTest(AppState& state, const std::wstring& path);
} // namespace ShellThumbs::App
