// SPDX-License-Identifier: MIT
// BlockquoteRenderer.hpp: Direct2D renderer for Markdown blockquotes and GitHub alert callouts.
#pragma once

#include "../MarkdownLayout.hpp"

/// Renders a `BlockType::Blockquote` or GitHub alert callout (`[!NOTE]`, `[!TIP]`, `[!IMPORTANT]`, `[!WARNING]`,
/// `[!CAUTION]`).
template <typename RenderBlocksFn>
static void RenderBlockquoteBlock(MarkdownPreviewData* data, const BlockNode& block, int drawY, int bPadX, int bMaxW,
                                  int indentLevel, RenderBlocksFn&& renderBlocks) {
    int boxH = block.height - 14;
    if (block.alertType != AlertType::None) {
        D2D1_COLOR_F alertCol = D2D1::ColorF(0.184f, 0.506f, 0.969f); // Note (#2f81f7)
        const wchar_t* alertTitle = L"Note";
        const wchar_t* alertGlyph = L"\xE946"; // Info
        if (block.alertType == AlertType::Tip) {
            alertCol = D2D1::ColorF(0.247f, 0.725f, 0.314f); // #3fb950
            alertTitle = L"Tip";
            alertGlyph = L"\xEA80"; // Lightbulb
        } else if (block.alertType == AlertType::Important) {
            alertCol = D2D1::ColorF(0.639f, 0.443f, 0.969f); // #a371f7
            alertTitle = L"Important";
            alertGlyph = L"\xE8BD"; // Message/Comment
        } else if (block.alertType == AlertType::Warning) {
            alertCol = D2D1::ColorF(0.824f, 0.600f, 0.133f); // #d29922
            alertTitle = L"Warning";
            alertGlyph = L"\xE7BA"; // Warning
        } else if (block.alertType == AlertType::Caution) {
            alertCol = D2D1::ColorF(0.973f, 0.318f, 0.286f); // #f85149
            alertTitle = L"Caution";
            alertGlyph = L"\xE783"; // ErrorBadge
        }

        ComPtr<ID2D1SolidColorBrush> bAlert;
        data->dcTarget->CreateSolidColorBrush(alertCol, &bAlert);
        data->dcTarget->FillRectangle(
            D2D1::RectF((float)bPadX, (float)drawY, (float)(bPadX + 3), (float)(drawY + boxH)), bAlert.Get());

        if (data->fmtIcon) {
            D2D1_RECT_F rcIco =
                D2D1::RectF((float)(bPadX + 16), (float)(drawY + 4), (float)(bPadX + 34), (float)(drawY + 24));
            data->dcTarget->DrawText(alertGlyph, 1, data->fmtIcon.Get(), &rcIco, bAlert.Get());
        }
        D2D1_RECT_F rcTitle =
            D2D1::RectF((float)(bPadX + 38), (float)(drawY + 2), (float)(bPadX + bMaxW), (float)(drawY + 26));
        data->dcTarget->DrawText(alertTitle, (UINT32)wcslen(alertTitle), data->fmtBodyBold.Get(), &rcTitle,
                                 bAlert.Get());

        RenderInlinesD2D(data, block.inlines, bPadX + 16, drawY + 30, bMaxW - 22, Align::Left, false);
    } else {
        D2D1_ROUNDED_RECT rr{D2D1::RectF((float)bPadX, (float)drawY, (float)(bPadX + bMaxW), (float)(drawY + boxH)),
                             4.0f, 4.0f};
        ComPtr<ID2D1SolidColorBrush> bBg, bBar;
        data->dcTarget->CreateSolidColorBrush(data->theme.blockquoteBgD2D, &bBg);
        data->dcTarget->CreateSolidColorBrush(data->theme.blockquoteBarD2D, &bBar);
        data->dcTarget->FillRoundedRectangle(&rr, bBg.Get());
        data->dcTarget->FillRectangle(
            D2D1::RectF((float)bPadX, (float)drawY, (float)(bPadX + 3), (float)(drawY + boxH)), bBar.Get());

        if (!block.childBlocks.empty()) {
            renderBlocks(renderBlocks, block.childBlocks, indentLevel + 1);
        } else {
            RenderInlinesD2D(data, block.inlines, bPadX + 18, drawY + 6, bMaxW - 24, Align::Left, false);
        }
    }
    return;
}
