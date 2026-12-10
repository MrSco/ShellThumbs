// SPDX-License-Identifier: MIT
// HeadingRenderer.hpp: Direct2D renderer for Markdown headings (H1-H6) and anchor targets.
#pragma once

#include "../MarkdownLayout.hpp"

/// Renders a `BlockType::Heading` (H1-H6) with DirectWrite, registers its anchor target, and draws H1/H2 dividers.
static void RenderHeadingBlock(MarkdownPreviewData* data, const BlockNode& block, int drawY, int bPadX, int bMaxW) {
    int hLineHeight = 40;
    IDWriteTextFormat* fmt = data->fmtH1.Get();
    if (block.headingLevel == 2) {
        fmt = data->fmtH2.Get();
        hLineHeight = 32;
    } else if (block.headingLevel == 3) {
        fmt = data->fmtH3.Get();
        hLineHeight = 26;
    } else if (block.headingLevel == 4) {
        fmt = data->fmtH4.Get();
        hLineHeight = 22;
    } else if (block.headingLevel == 5) {
        fmt = data->fmtH5.Get();
        hLineHeight = 20;
    } else if (block.headingLevel == 6) {
        fmt = data->fmtH6.Get();
        hLineHeight = 18;
    }

    std::wstring headingStr;
    for (const auto& sp : block.inlines)
        headingStr += sp.text;

    int measuredH = hLineHeight;
    ComPtr<IDWriteTextLayout> tl;
    if (data->dwriteFactory && fmt && !headingStr.empty()) {
        data->dwriteFactory->CreateTextLayout(headingStr.c_str(), (UINT32)headingStr.size(), fmt, (float)bMaxW,
                                              10000.0f, &tl);
        if (tl) {
            DWRITE_TEXT_METRICS tm{};
            if (SUCCEEDED(tl->GetMetrics(&tm))) {
                measuredH = (std::max)(measuredH, (int)ceilf(tm.height));
            }
        }
    }

    ComPtr<ID2D1SolidColorBrush> bTxt;
    data->dcTarget->CreateSolidColorBrush(
        block.headingLevel == 6 ? data->theme.textSecondaryD2D : data->theme.textPrimaryD2D, &bTxt);

    if (tl) {
        if (block.alignment == Align::Center) {
            tl->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        } else if (block.alignment == Align::Right) {
            tl->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
        } else {
            tl->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
        }
        data->dcTarget->DrawTextLayout(D2D1::Point2F((float)bPadX, (float)(drawY + 14)), tl.Get(), bTxt.Get(),
                                       D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
    } else {
        D2D1_RECT_F rcH =
            D2D1::RectF((float)bPadX, (float)(drawY + 14), (float)(bPadX + bMaxW), (float)(drawY + 14 + measuredH));
        data->dcTarget->DrawText(headingStr.c_str(), (UINT32)headingStr.size(), fmt, &rcH, bTxt.Get(),
                                 D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
    }

    if (block.headingLevel <= 2) {
        ComPtr<ID2D1SolidColorBrush> bLine;
        data->dcTarget->CreateSolidColorBrush(data->theme.hrLineD2D, &bLine);
        float lineY = (float)(drawY + 14 + measuredH + 7) + 0.5f;
        data->dcTarget->DrawLine(D2D1::Point2F((float)bPadX, lineY), D2D1::Point2F((float)(bPadX + bMaxW), lineY),
                                 bLine.Get(), 1.0f);
    }
    return;
}
