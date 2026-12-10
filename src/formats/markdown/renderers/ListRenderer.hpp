// SPDX-License-Identifier: MIT
// ListRenderer.hpp: Direct2D renderer for ordered, unordered, and task lists.
#pragma once

#include "../MarkdownLayout.hpp"

/// Renders a `BlockType::List` (ordered, unordered, and task checkboxes) with nested indentation.
template <typename RenderBlocksFn>
static void RenderListBlock(MarkdownPreviewData* data, const BlockNode& block, int drawY, int bPadX, int /*bMaxW*/,
                            int indentLevel, int maxW, int padX, RenderBlocksFn&& renderBlocks) {
    int curItemY = drawY;
    for (const auto& item : block.listItems) {
        int itemX = bPadX + 12 + item.indentLevel * 20;

        if (item.isTask) {
            int boxSize = 18;
            int boxY = curItemY + 4;
            D2D1_ROUNDED_RECT rr{
                D2D1::RectF((float)itemX, (float)boxY, (float)(itemX + boxSize), (float)(boxY + boxSize)), 4.0f, 4.0f};
            ComPtr<ID2D1SolidColorBrush> bBox;

            if (item.isChecked) {
                data->dcTarget->CreateSolidColorBrush(data->theme.accentD2D, &bBox);
                data->dcTarget->FillRoundedRectangle(&rr, bBox.Get());
                ComPtr<ID2D1SolidColorBrush> bChk;
                data->dcTarget->CreateSolidColorBrush(
                    data->theme.isDark ? D2D1::ColorF(0.1f, 0.1f, 0.1f) : D2D1::ColorF(1.0f, 1.0f, 1.0f), &bChk);
                data->dcTarget->DrawLine(D2D1::Point2F(itemX + 4.5f, boxY + 9.5f),
                                         D2D1::Point2F(itemX + 7.5f, boxY + 12.5f), bChk.Get(), 2.0f);
                data->dcTarget->DrawLine(D2D1::Point2F(itemX + 7.5f, boxY + 12.5f),
                                         D2D1::Point2F(itemX + 13.5f, boxY + 5.5f), bChk.Get(), 2.0f);
            } else {
                D2D1_ROUNDED_RECT rrBorder{D2D1::RectF((float)itemX + 0.5f, (float)boxY + 0.5f,
                                                       (float)(itemX + boxSize) - 0.5f, (float)(boxY + boxSize) - 0.5f),
                                           4.0f, 4.0f};
                data->dcTarget->CreateSolidColorBrush(data->theme.borderD2D, &bBox);
                data->dcTarget->DrawRoundedRectangle(&rrBorder, bBox.Get(), 1.0f);
            }
        } else if (item.number > 0) {
            wchar_t numBuf[16];
            swprintf_s(numBuf, L"%d.", item.number);
            ComPtr<ID2D1SolidColorBrush> bNum;
            data->dcTarget->CreateSolidColorBrush(data->theme.textSecondaryD2D, &bNum);
            ComPtr<IDWriteTextLayout> tlNum;
            data->dwriteFactory->CreateTextLayout(numBuf, (UINT32)wcslen(numBuf), data->fmtBody.Get(), 22.0f, 24.0f,
                                                  &tlNum);
            if (tlNum) {
                tlNum->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                data->dcTarget->DrawTextLayout(D2D1::Point2F((float)itemX, (float)curItemY), tlNum.Get(), bNum.Get());
            } else {
                D2D1_RECT_F rcNum =
                    D2D1::RectF((float)itemX, (float)curItemY, (float)(itemX + 22), (float)(curItemY + 24));
                data->dcTarget->DrawText(numBuf, (UINT32)wcslen(numBuf), data->fmtBody.Get(), &rcNum, bNum.Get());
            }
        } else {
            const wchar_t* bullet = (item.indentLevel == 0)   ? L"\x2022"
                                    : (item.indentLevel == 1) ? L"\x25E6"
                                                              : L"\x25AA";
            ComPtr<ID2D1SolidColorBrush> bBul;
            data->dcTarget->CreateSolidColorBrush(data->theme.textPrimaryD2D, &bBul);
            ComPtr<IDWriteTextLayout> tlBul;
            data->dwriteFactory->CreateTextLayout(bullet, 1, data->fmtBody.Get(), 16.0f, 24.0f, &tlBul);
            if (tlBul) {
                tlBul->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                data->dcTarget->DrawTextLayout(D2D1::Point2F((float)itemX, (float)curItemY), tlBul.Get(), bBul.Get());
            } else {
                D2D1_RECT_F rcB =
                    D2D1::RectF((float)itemX, (float)curItemY, (float)(itemX + 16), (float)(curItemY + 24));
                data->dcTarget->DrawText(bullet, 1, data->fmtBody.Get(), &rcB, bBul.Get());
            }
        }

        int contentX = itemX + (item.isTask ? 24 : (item.number > 0 ? 20 : 18));
        int contentW = maxW - (contentX - padX);
        int h = RenderInlinesD2D(data, item.inlines, contentX, curItemY, contentW, Align::Left, false);
        curItemY += (std::max)(h, 22) + 4;
        if (!item.childBlocks.empty()) {
            curItemY += 4;
            renderBlocks(renderBlocks, item.childBlocks, indentLevel + 1);
            for (const auto& cb : item.childBlocks)
                curItemY += cb.height;
        }
    }
    return;
}
