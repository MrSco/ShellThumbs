// SPDX-License-Identifier: MIT
// CodeBlockRenderer.hpp: Direct2D renderer for fenced/indented Markdown code blocks with copy button.
#pragma once

#include "../MarkdownLayout.hpp"

/// Renders a `BlockType::CodeBlock` with language header, copy button hit target, and syntax-highlighted lines.
static void RenderCodeBlock(MarkdownPreviewData* data, const BlockNode& block, int drawY, int bPadX, int bMaxW) {
    if (block.codeVisualLines == 0 || block.codeVisualRuns.empty()) {
        LayoutCodeBlock(data, const_cast<BlockNode&>(block), bMaxW);
    }

    int blockH = block.height - 16;
    int headerH = 32;
    D2D1_ROUNDED_RECT rr{D2D1::RectF((float)bPadX + 0.5f, (float)drawY + 0.5f, (float)(bPadX + bMaxW) - 0.5f,
                                     (float)(drawY + blockH) - 0.5f),
                         6.0f, 6.0f};
    ComPtr<ID2D1SolidColorBrush> bBg, bBrd;
    data->dcTarget->CreateSolidColorBrush(data->theme.codeBgD2D, &bBg);
    data->dcTarget->CreateSolidColorBrush(data->theme.codeBorderD2D, &bBrd);
    data->dcTarget->FillRoundedRectangle(&rr, bBg.Get());
    data->dcTarget->DrawRoundedRectangle(&rr, bBrd.Get(), 1.0f);

    // 1. Header divider line
    float divY = (float)(drawY + headerH) - 0.5f;
    data->dcTarget->DrawLine(D2D1::Point2F((float)bPadX + 1.0f, divY),
                             D2D1::Point2F((float)(bPadX + bMaxW) - 1.0f, divY), bBrd.Get(), 1.0f);

    // 2. Language / Format tag on left
    std::wstring langName = GetDisplayLangName(block.codeLang);
    ComPtr<ID2D1SolidColorBrush> bLang;
    data->dcTarget->CreateSolidColorBrush(data->theme.textSecondaryD2D, &bLang);
    D2D1_RECT_F rcLang =
        D2D1::RectF((float)(bPadX + 14), (float)drawY, (float)(bPadX + bMaxW - 60), (float)(drawY + headerH));
    data->dcTarget->DrawText(langName.c_str(), (UINT32)langName.size(), data->fmtSmall.Get(), &rcLang, bLang.Get());

    // 3. Copy button on right (\uE8C8)
    int btnW = 28;
    int btnH = 24;
    int btnX = bPadX + bMaxW - btnW - 6;
    int btnY = drawY + 4;
    bool isHovered = (data->hoveredCopyBlockId == block.codeBlockId && block.codeBlockId != 0);
    bool isCopied = (data->copiedCopyBlockId == block.codeBlockId && block.codeBlockId != 0);

    if (isHovered) {
        D2D1_ROUNDED_RECT btnRr{D2D1::RectF((float)btnX, (float)btnY, (float)(btnX + btnW), (float)(btnY + btnH)), 4.0f,
                                4.0f};
        ComPtr<ID2D1SolidColorBrush> bHover;
        data->dcTarget->CreateSolidColorBrush(data->theme.isDark ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.10f)
                                                                 : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.08f),
                                              &bHover);
        data->dcTarget->FillRoundedRectangle(&btnRr, bHover.Get());
    }

    ComPtr<ID2D1SolidColorBrush> bIcon;
    if (isCopied) {
        data->dcTarget->CreateSolidColorBrush(data->theme.accentD2D, &bIcon);
    } else {
        data->dcTarget->CreateSolidColorBrush(isHovered ? data->theme.textPrimaryD2D : data->theme.textSecondaryD2D,
                                              &bIcon);
    }

    wchar_t glyphStr[2] = {isCopied ? (wchar_t)0xE73E : (wchar_t)0xE8C8, 0};
    D2D1_RECT_F rcIcon = D2D1::RectF((float)btnX, (float)btnY, (float)(btnX + btnW), (float)(btnY + btnH));
    if (data->fmtIcon) {
        data->dcTarget->DrawText(glyphStr, 1, data->fmtIcon.Get(), &rcIcon, bIcon.Get());
    }

    // Register Copy Hit Target
    if (block.codeBlockId != 0) {
        CopyHitTarget ctarget;
        ctarget.bounds = {btnX, btnY, btnX + btnW, btnY + btnH};
        ctarget.codeBlockId = block.codeBlockId;
        for (size_t l = 0; l < block.codeLines.size(); ++l) {
            if (l > 0) ctarget.codeText += L"\r\n";
            ctarget.codeText += block.codeLines[l];
        }
        data->copyTargets.push_back(ctarget);
    }

    // 4. Draw Wrapped Code Visual Runs
    int codeLineH = 20;
    int codeStartY = drawY + headerH + 10;
    int codeStartX = bPadX + 14;

    for (const auto& run : block.codeVisualRuns) {
        int lineY = codeStartY + run.visualLine * codeLineH;
        int lineX = codeStartX + run.x;

        ComPtr<ID2D1SolidColorBrush> bTok;
        data->dcTarget->CreateSolidColorBrush(ColorRefToD2D(run.color), &bTok);

        D2D1_RECT_F rcTok =
            D2D1::RectF((float)lineX, (float)lineY, (float)(lineX + run.width), (float)(lineY + codeLineH));
        data->dcTarget->DrawText(run.text.c_str(), (UINT32)run.text.size(), data->fmtCode.Get(), &rcTok, bTok.Get());
    }
    return;
}
