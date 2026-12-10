// SPDX-License-Identifier: MIT
// HtmlBlockRenderer.hpp: Direct2D renderers for paragraphs, thematic breaks, and <details> blocks.
#pragma once

#include "../MarkdownLayout.hpp"

/// Renders a `BlockType::Paragraph` using `RenderInlinesD2D`.
static void RenderParagraphBlock(MarkdownPreviewData* data, const BlockNode& block, int drawY, int bPadX, int bMaxW) {
    RenderInlinesD2D(data, block.inlines, bPadX, drawY, bMaxW, block.alignment, false);
}

/// Renders a `BlockType::ThematicBreak` horizontal rule.
static void RenderThematicBreakBlock(MarkdownPreviewData* data, const BlockNode& /*block*/, int drawY, int bPadX,
                                     int bMaxW) {
    ComPtr<ID2D1SolidColorBrush> bLine;
    data->dcTarget->CreateSolidColorBrush(data->theme.hrLineD2D, &bLine);
    float hy = (float)(drawY + 12) + 0.5f;
    data->dcTarget->DrawLine(D2D1::Point2F((float)bPadX, hy), D2D1::Point2F((float)(bPadX + bMaxW), hy), bLine.Get(),
                             1.0f);
}

/// Renders a `BlockType::Details` collapsible `<details>`/`<summary>` block and its child blocks when expanded.
template <typename RenderBlocksFn>
static void RenderDetailsBlock(MarkdownPreviewData* data, const BlockNode& block, int drawY, int bPadX, int bMaxW,
                               int indentLevel, RenderBlocksFn&& renderBlocks) {
    // Draw Interactive Disclosure Triangle aligned at bPadX
    const wchar_t* triangle = block.isOpen ? L"\x25BC" : L"\x25B6";
    ComPtr<ID2D1SolidColorBrush> bTri;
    data->dcTarget->CreateSolidColorBrush(data->theme.textSecondaryD2D, &bTri);
    D2D1_RECT_F rcTri = D2D1::RectF((float)bPadX, (float)(drawY + 2), (float)(bPadX + 16), (float)(drawY + 22));
    data->dcTarget->DrawText(triangle, 1, data->fmtSmall.Get(), &rcTri, bTri.Get());

    // Draw Summary inlines aligned with list content at bPadX + 18
    RenderInlinesD2D(data, block.summaryInlines, bPadX + 18, drawY, bMaxW - 18, Align::Left, false);

    // Register Toggle Hit Target
    ToggleHitTarget tht;
    tht.bounds = {bPadX, drawY, bPadX + bMaxW, drawY + 26};
    tht.detailsId = block.detailsId;
    data->toggleTargets.push_back(tht);

    if (block.isOpen) {
        renderBlocks(renderBlocks, block.childBlocks, indentLevel + 1);
    }
}
