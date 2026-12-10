// SPDX-License-Identifier: MIT
// TableRenderer.hpp: Direct2D renderer for GFM Markdown tables with horizontal scrollbars.
#pragma once

#include "../MarkdownLayout.hpp"

/// Renders a `BlockType::Table` with cell borders, alternating row backgrounds, and horizontal scrollbar support.
static void RenderTableBlock(MarkdownPreviewData* data, const BlockNode& block, int drawY, int bPadX, int bMaxW) {
    size_t cols = block.table.colAlignments.size();
    if (cols == 0) return;

    if (block.table.colWidths.size() < cols || block.table.rowHeights.size() < block.table.rows.size() ||
        block.table.totalTableH == 0) {
        LayoutTable(data, const_cast<BlockNode&>(block), bMaxW);
    }

    const auto& colWidths = block.table.colWidths;
    const auto& rowHeights = block.table.rowHeights;
    int totalTableH = block.table.totalTableH;
    int totalTableW = block.table.totalTableW > 0 ? block.table.totalTableW : bMaxW;
    bool hasHScroll = (totalTableW > bMaxW);
    int gridH = hasHScroll ? (totalTableH - 16) : totalTableH;
    int headerH = block.table.headerRow.empty() ? 0 : (block.table.headerHeight > 0 ? block.table.headerHeight : 38);
    int scrollX = hasHScroll ? (std::clamp)(block.table.scrollX, 0, totalTableW - bMaxW) : 0;

    D2D1_RECT_F tblRect = D2D1::RectF((float)bPadX + 0.5f, (float)drawY + 0.5f, (float)(bPadX + bMaxW) - 0.5f,
                                      (float)(drawY + gridH) - 0.5f);
    ComPtr<ID2D1SolidColorBrush> bBrd, bGrid, bRowAlt;
    data->dcTarget->CreateSolidColorBrush(data->theme.tableBorderD2D, &bBrd);
    data->dcTarget->CreateSolidColorBrush(
        data->theme.isDark ? ColorRefToD2D(RGB(42, 42, 42)) : ColorRefToD2D(RGB(230, 230, 230)), &bGrid);
    data->dcTarget->CreateSolidColorBrush(data->theme.tableRowAltBgD2D, &bRowAlt);

    // Outer table clip for horizontal scrolling and alternating row fills
    data->dcTarget->PushAxisAlignedClip(D2D1::RectF((float)bPadX + 1.0f, (float)drawY + 1.0f,
                                                    (float)(bPadX + bMaxW) - 1.0f, (float)(drawY + gridH) - 1.0f),
                                        D2D1_ANTIALIAS_MODE_ALIASED);

    // Render Header Row Cells
    int curColX = bPadX - scrollX;
    for (size_t c = 0; c < block.table.headerRow.size() && c < cols; ++c) {
        int cW = colWidths[c];
        int cellW = (std::max)(10, cW - 24);
        if (curColX + cW > bPadX && curColX < bPadX + bMaxW) {
            int cellH = RenderInlinesD2D(data, block.table.headerRow[c].inlines, 0, 0, cellW,
                                         block.table.headerRow[c].align, true);
            int contentH = (std::max)(20, cellH - 4);
            int cellY = drawY + (std::max)(4, (headerH - contentH) / 2);
            RenderInlinesD2D(data, block.table.headerRow[c].inlines, curColX + 12, cellY, cellW,
                             block.table.headerRow[c].align, false);
        }
        curColX += cW;
    }

    // Header bottom divider
    float hdrLineY = (float)(drawY + headerH) - 0.5f;
    data->dcTarget->DrawLine(D2D1::Point2F((float)bPadX + 1.0f, hdrLineY),
                             D2D1::Point2F((float)(bPadX + bMaxW) - 1.0f, hdrLineY), bBrd.Get(), 1.0f);

    // Render Data Rows
    int curRowY = drawY + headerH;
    for (size_t r = 0; r < block.table.rows.size(); ++r) {
        int rh = rowHeights[r];
        if (r % 2 == 1) {
            D2D1_RECT_F rowBgRect =
                D2D1::RectF((float)bPadX + 1.0f, (float)curRowY, (float)(bPadX + bMaxW) - 1.0f, (float)(curRowY + rh));
            data->dcTarget->FillRectangle(rowBgRect, bRowAlt.Get());
        }
        if (r > 0) {
            float rowLineY = (float)curRowY - 0.5f;
            data->dcTarget->DrawLine(D2D1::Point2F((float)bPadX + 1.0f, rowLineY),
                                     D2D1::Point2F((float)(bPadX + bMaxW) - 1.0f, rowLineY), bGrid.Get(), 1.0f);
        }

        curColX = bPadX - scrollX;
        for (size_t c = 0; c < block.table.rows[r].size() && c < cols; ++c) {
            int cW = colWidths[c];
            int cellW = (std::max)(10, cW - 24);
            if (curColX + cW > bPadX && curColX < bPadX + bMaxW) {
                int cellH = RenderInlinesD2D(data, block.table.rows[r][c].inlines, 0, 0, cellW,
                                             block.table.rows[r][c].align, true);
                int contentH = (std::max)(20, cellH - 4);
                int cellY = curRowY + (std::max)(4, (rh - contentH) / 2);
                RenderInlinesD2D(data, block.table.rows[r][c].inlines, curColX + 12, cellY, cellW,
                                 block.table.rows[r][c].align, false);
            }
            curColX += cW;
        }
        curRowY += rh;
    }

    // Vertical column dividers
    int divX = bPadX - scrollX;
    for (size_t c = 0; c < cols - 1; ++c) {
        divX += colWidths[c];
        if (divX > bPadX && divX < bPadX + bMaxW) {
            float colLineX = (float)divX - 0.5f;
            data->dcTarget->DrawLine(D2D1::Point2F(colLineX, (float)drawY + 1.0f),
                                     D2D1::Point2F(colLineX, (float)(drawY + headerH)), bBrd.Get(), 1.0f);
            data->dcTarget->DrawLine(D2D1::Point2F(colLineX, (float)(drawY + headerH)),
                                     D2D1::Point2F(colLineX, (float)(drawY + gridH) - 1.0f), bGrid.Get(), 1.0f);
        }
    }

    data->dcTarget->PopAxisAlignedClip();

    // Crisp 1px pixel-aligned outer border matching CsvRender
    data->dcTarget->DrawRectangle(tblRect, bBrd.Get(), 1.0f);

    // Native Windows horizontal scrollbar under table when table exceeds viewport width
    if (hasHScroll) {
        int sbH = (std::min)(16, (std::max)(12, GetSystemMetrics(SM_CYHSCROLL)));
        int trackY = drawY + gridH + 1;
        MarkdownPreviewData::ActiveTableScrollBar activeSb;
        activeSb.table = const_cast<TableData*>(&block.table);
        activeSb.rect = {bPadX, trackY, bPadX + bMaxW, trackY + sbH};
        activeSb.maxScroll = totalTableW;
        activeSb.page = bMaxW;
        activeSb.pos = scrollX;
        data->frameTableScrollBars.push_back(activeSb);

        TableScrollTarget tst;
        tst.table = const_cast<TableData*>(&block.table);
        tst.tableBounds = {bPadX, drawY, bPadX + bMaxW, drawY + totalTableH};
        tst.maxScrollX = totalTableW - bMaxW;
        data->tableScrollTargets.push_back(tst);
    }

    return;
}
