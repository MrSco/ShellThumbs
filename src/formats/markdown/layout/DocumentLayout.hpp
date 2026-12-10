// SPDX-License-Identifier: MIT
// DocumentLayout.hpp: Block-level layout pass (tables, code blocks, document flow) for Markdown.
#pragma once

#include "InlineLayout.hpp"
#include "../renderers/MathRenderer.hpp"

static void LayoutTable(MarkdownPreviewData* data, BlockNode& block, int bMaxW) {
    size_t cols = block.table.colAlignments.size();
    if (cols == 0) {
        block.table.totalTableH = 0;
        return;
    }

    // Determine column widths based on actual content width (cap images to proportional column share)
    int maxCellImgW = (std::max)(120, bMaxW / (int)cols - 28);
    std::vector<int> colDesired(cols, 80);
    for (size_t c = 0; c < block.table.headerRow.size() && c < cols; ++c) {
        int w = MeasureInlinesWidth(data, block.table.headerRow[c].inlines, maxCellImgW);
        colDesired[c] = (std::max)(colDesired[c], w + 28);
    }
    for (size_t r = 0; r < block.table.rows.size(); ++r) {
        for (size_t c = 0; c < block.table.rows[r].size() && c < cols; ++c) {
            int w = MeasureInlinesWidth(data, block.table.rows[r][c].inlines, maxCellImgW);
            colDesired[c] = (std::max)(colDesired[c], w + 28);
        }
    }

    block.table.colWidths.resize(cols);
    int totalDesired = 0;
    for (int w : colDesired)
        totalDesired += w;

    if (totalDesired <= bMaxW) {
        // Table fits within viewport: expand columns proportionally to fill bMaxW
        int remW = bMaxW;
        for (size_t c = 0; c < cols; ++c) {
            if (c == cols - 1) {
                block.table.colWidths[c] = (std::max)(40, remW);
            } else {
                int colW = (int)((float)colDesired[c] / (float)(std::max)(1, totalDesired) * bMaxW);
                block.table.colWidths[c] = (std::max)(colDesired[c], colW);
                remW -= block.table.colWidths[c];
            }
        }
        block.table.totalTableW = bMaxW;
        block.table.scrollX = 0;
    } else {
        // Table exceeds viewport: keep longest content width per column and enable horizontal scrollbar
        for (size_t c = 0; c < cols; ++c) {
            block.table.colWidths[c] = colDesired[c];
        }
        block.table.totalTableW = totalDesired;
        int maxScrollX = totalDesired - bMaxW;
        block.table.scrollX = (std::clamp)(block.table.scrollX, 0, maxScrollX);
    }

    int headerH = block.table.headerRow.empty() ? 0 : 38;
    for (size_t c = 0; c < block.table.headerRow.size() && c < cols; ++c) {
        int cW = block.table.colWidths[c];
        int h = RenderInlinesD2D(data, block.table.headerRow[c].inlines, 0, 0, (std::max)(10, cW - 24),
                                 block.table.headerRow[c].align, true);
        headerH = (std::max)(headerH, h + 14);
    }
    block.table.headerHeight = headerH;

    block.table.rowHeights.assign(block.table.rows.size(), 36);
    for (size_t r = 0; r < block.table.rows.size(); ++r) {
        for (size_t c = 0; c < block.table.rows[r].size() && c < cols; ++c) {
            int cW = block.table.colWidths[c];
            int h = RenderInlinesD2D(data, block.table.rows[r][c].inlines, 0, 0, (std::max)(10, cW - 24),
                                     block.table.rows[r][c].align, true);
            block.table.rowHeights[r] = (std::max)(block.table.rowHeights[r], h + 14);
        }
    }

    block.table.totalTableH = headerH;
    for (int rh : block.table.rowHeights)
        block.table.totalTableH += rh;
    if (block.table.totalTableW > bMaxW) {
        block.table.totalTableH += 16; // Space for horizontal scrollbar below table
    }
}

static void CopyTextToClipboard(HWND hwnd, const std::wstring& text) {
    if (!OpenClipboard(hwnd)) return;
    EmptyClipboard();
    size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (hMem) {
        void* pMem = GlobalLock(hMem);
        if (pMem) {
            memcpy(pMem, text.c_str(), bytes);
            GlobalUnlock(hMem);
            SetClipboardData(CF_UNICODETEXT, hMem);
        }
    }
    CloseClipboard();
}

static std::wstring GetDisplayLangName(const std::wstring& tag) {
    if (tag.empty()) return L"Code";
    std::wstring lower = tag;
    for (auto& ch : lower)
        ch = (wchar_t)towlower(ch);

    if (lower == L"cpp" || lower == L"c++" || lower == L"cxx" || lower == L"cc") return L"C++";
    if (lower == L"c") return L"C";
    if (lower == L"csharp" || lower == L"cs") return L"C#";
    if (lower == L"python" || lower == L"py") return L"Python";
    if (lower == L"javascript" || lower == L"js") return L"JavaScript";
    if (lower == L"typescript" || lower == L"ts") return L"TypeScript";
    if (lower == L"json") return L"JSON";
    if (lower == L"html" || lower == L"htm") return L"HTML";
    if (lower == L"xml") return L"XML";
    if (lower == L"css") return L"CSS";
    if (lower == L"scss" || lower == L"sass") return L"SCSS";
    if (lower == L"rust" || lower == L"rs") return L"Rust";
    if (lower == L"go" || lower == L"golang") return L"Go";
    if (lower == L"sql") return L"SQL";
    if (lower == L"bash" || lower == L"sh" || lower == L"shell" || lower == L"zsh") return L"Shell";
    if (lower == L"powershell" || lower == L"ps1") return L"PowerShell";
    if (lower == L"bat" || lower == L"cmd") return L"Batch";
    if (lower == L"yaml" || lower == L"yml") return L"YAML";
    if (lower == L"markdown" || lower == L"md") return L"Markdown";
    if (lower == L"ini" || lower == L"toml") return L"Config";
    if (lower == L"java") return L"Java";
    if (lower == L"kotlin" || lower == L"kt") return L"Kotlin";
    if (lower == L"swift") return L"Swift";
    if (lower == L"php") return L"PHP";
    if (lower == L"ruby" || lower == L"rb") return L"Ruby";
    if (lower == L"lua") return L"Lua";
    if (lower == L"r") return L"R";
    if (lower == L"glsl" || lower == L"hlsl") return L"Shader";

    std::wstring disp = tag;
    if (!disp.empty()) disp[0] = (wchar_t)towupper(disp[0]);
    return disp;
}

static void LayoutCodeBlock(MarkdownPreviewData* data, BlockNode& block, int bMaxW) {
    block.codeVisualRuns.clear();
    block.codeVisualLines = 0;

    int headerH = 32;
    int codeMaxW = bMaxW - 28;
    if (codeMaxW < 120) codeMaxW = 120;

    int visualLine = 0;
    CodeLang lang = GetLangFromTag(block.codeLang);
    bool inMultiComment = false;
    int bracketDepth = 0;

    for (size_t l = 0; l < block.codeLines.size(); ++l) {
        const std::wstring& line = block.codeLines[l];
        if (line.empty()) {
            visualLine++;
            continue;
        }

        std::vector<TokenRun> tokens = TokenizeLine(line, lang, inMultiComment, bracketDepth);

        ComPtr<IDWriteTextLayout> tl;
        HRESULT hr = data->dwriteFactory->CreateTextLayout(line.c_str(), (UINT32)line.size(), data->fmtCode.Get(),
                                                           (float)codeMaxW, 10000.0f, &tl);

        if (SUCCEEDED(hr) && tl) {
            tl->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
            UINT32 lineCount = 0;
            tl->GetLineMetrics(nullptr, 0, &lineCount);
            if (lineCount > 0) {
                std::vector<DWRITE_LINE_METRICS> lm(lineCount);
                tl->GetLineMetrics(lm.data(), lineCount, &lineCount);

                size_t charOffset = 0;
                for (UINT32 k = 0; k < lineCount; ++k) {
                    if (charOffset >= line.size()) break;
                    size_t len = (std::min)((size_t)lm[k].length, line.size() - charOffset);
                    size_t lineEnd = charOffset + len;
                    while (lineEnd > charOffset && (line[lineEnd - 1] == L'\r' || line[lineEnd - 1] == L'\n'))
                        lineEnd--;

                    if (lineEnd > charOffset) {
                        float xLineStart = 0.0f, yDummy = 0.0f;
                        DWRITE_HIT_TEST_METRICS htm{};
                        tl->HitTestTextPosition((UINT32)charOffset, FALSE, &xLineStart, &yDummy, &htm);

                        for (const auto& tok : tokens) {
                            size_t tokStart = (std::max)(charOffset, (size_t)tok.start);
                            size_t tokEnd = (std::min)(lineEnd, (size_t)(tok.start + tok.length));
                            if (tokStart >= tokEnd) continue;

                            float xTok = xLineStart;
                            if (tokStart > charOffset) {
                                tl->HitTestTextPosition((UINT32)tokStart, FALSE, &xTok, &yDummy, &htm);
                            }
                            int xPx = (std::max)(0, (int)std::round(xTok - xLineStart));
                            block.codeVisualRuns.push_back({visualLine, xPx, (std::max)(1, codeMaxW - xPx),
                                                            GetTokenColor(tok.type, data->theme),
                                                            line.substr(tokStart, tokEnd - tokStart)});
                        }
                    }
                    visualLine++;
                    charOffset += lm[k].length;
                }
            } else {
                block.codeVisualRuns.push_back({visualLine++, 0, codeMaxW, data->theme.textPrimary, line});
            }
        } else {
            block.codeVisualRuns.push_back({visualLine++, 0, codeMaxW, data->theme.textPrimary, line});
        }
    }

    block.codeVisualLines = (std::max)(1, visualLine);
    int codeLineH = 20;
    // Total block height: header (32px) + top/bottom padding inside card (22px) + code lines + bottom margin (16px)
    block.height = headerH + 22 + block.codeVisualLines * codeLineH + 16;
}

// ─────────────────────────────────────────────────────────────────────────────
// Full Document Layout Calculation
// ─────────────────────────────────────────────────────────────────────────────

static void ComputeDocumentLayout(MarkdownPreviewData* data, int contentWidth) {
    if (!data) return;
    EnsureD2D(data);

    int maxW = 880;
    int padX = 36;
    if (contentWidth > 880 + 72) {
        padX = (contentWidth - 880) / 2;
        maxW = 880;
    } else {
        padX = (contentWidth < 360) ? (std::max)(12, contentWidth / 20) : 36;
        maxW = (std::max)(120, contentWidth - padX * 2);
    }

    int curY = 24;
    data->headingTargets.clear();

    auto computeBlocks = [&](auto& self, std::vector<BlockNode>& blocks, int indentLevel) -> void {
        for (auto& block : blocks) {
            block.y = curY;
            int bPadX = padX + indentLevel * 24;
            int bMaxW = maxW - indentLevel * 24;

            switch (block.type) {
            case BlockType::Heading: {
                curY += 14;
                IDWriteTextFormat* fmt = data->fmtH1.Get();
                if (block.headingLevel == 2)
                    fmt = data->fmtH2.Get();
                else if (block.headingLevel == 3)
                    fmt = data->fmtH3.Get();
                else if (block.headingLevel == 4)
                    fmt = data->fmtH4.Get();
                else if (block.headingLevel == 5)
                    fmt = data->fmtH5.Get();
                else if (block.headingLevel == 6)
                    fmt = data->fmtH6.Get();

                std::wstring headingStr;
                for (const auto& sp : block.inlines)
                    headingStr += sp.text;

                int measuredH = 36;
                if (block.headingLevel == 2)
                    measuredH = 30;
                else if (block.headingLevel == 3)
                    measuredH = 26;
                else if (block.headingLevel >= 4)
                    measuredH = 22;

                if (data->dwriteFactory && fmt && !headingStr.empty()) {
                    ComPtr<IDWriteTextLayout> tl;
                    data->dwriteFactory->CreateTextLayout(headingStr.c_str(), (UINT32)headingStr.size(), fmt,
                                                          (float)bMaxW, 10000.0f, &tl);
                    if (tl) {
                        DWRITE_TEXT_METRICS tm{};
                        if (SUCCEEDED(tl->GetMetrics(&tm))) {
                            measuredH = (std::max)(measuredH, (int)ceilf(tm.height));
                        }
                    }
                }

                HeadingTarget ht;
                ht.plainText = headingStr;
                ht.slug = MakeHeadingSlug(headingStr);
                ht.y = curY;
                data->headingTargets.push_back(ht);

                curY += measuredH + (block.headingLevel <= 2 ? 18 : 8);
                block.height = curY - block.y;
                break;
            }

            case BlockType::Paragraph: {
                int h = RenderInlinesD2D(data, block.inlines, bPadX, curY, bMaxW, block.alignment, true);
                curY += h + 8;
                block.height = curY - block.y;
                break;
            }

            case BlockType::Blockquote: {
                if (!block.childBlocks.empty()) {
                    curY += (indentLevel > 0) ? 2 : 6;
                    self(self, block.childBlocks, indentLevel + 1);
                    if (block.childBlocks.back().type != BlockType::Blockquote) {
                        curY += 6;
                    }
                } else {
                    int textH =
                        RenderInlinesD2D(data, block.inlines, bPadX + 18, curY + 6, bMaxW - 24, Align::Left, true);
                    int alertHeaderH = (block.alertType != AlertType::None) ? 28 : 0;
                    curY += alertHeaderH + textH + 24;
                }
                block.height = curY - block.y;
                break;
            }

            case BlockType::CodeBlock: {
                LayoutCodeBlock(data, block, bMaxW);
                curY += block.height;
                break;
            }

            case BlockType::MathBlock: {
                LayoutMathBlock(data, block, bMaxW);
                curY += block.height;
                break;
            }

            case BlockType::Table: {
                LayoutTable(data, block, bMaxW);
                curY += block.table.totalTableH + 20;
                block.height = curY - block.y;
                break;
            }

            case BlockType::List: {
                for (auto& item : block.listItems) {
                    int itemX = bPadX + 12 + item.indentLevel * 20;
                    int contentX = itemX + (item.isTask ? 24 : (item.number > 0 ? 20 : 18));
                    int contentW = maxW - (contentX - padX);
                    int h = RenderInlinesD2D(data, item.inlines, contentX, curY, contentW, Align::Left, true);
                    curY += (std::max)(h, 22) + 4;
                    if (!item.childBlocks.empty()) {
                        curY += 4;
                        self(self, item.childBlocks, indentLevel + 1);
                    }
                }
                curY += 6;
                block.height = curY - block.y;
                break;
            }

            case BlockType::ThematicBreak: {
                curY += 24;
                block.height = curY - block.y;
                break;
            }

            case BlockType::Details: {
                int summaryH = 26;
                curY += summaryH;
                if (block.isOpen) {
                    self(self, block.childBlocks, indentLevel + 1);
                }
                curY += 6;
                block.height = curY - block.y;
                break;
            }

            case BlockType::Video: {
                if (!IsMarkdownVideoPlayerEnabled()) {
                    curY += 38 + 14;
                    block.height = curY - block.y;
                    break;
                }
                std::wstring resolved = block.videoSrc;
                bool isWeb = (resolved.compare(0, 7, L"http://") == 0 || resolved.compare(0, 8, L"https://") == 0);
                if (isWeb) {
                    if (!ShouldLoadRemoteAsset(resolved)) {
                        resolved.clear();
                    } else {
                        std::wstring localCached = GetLocalCachePathForUrl(resolved, L".mp4");
                        if (PathFileExistsW(localCached.c_str())) {
                            resolved = localCached;
                        } else {
                            DownloadUrlAsync(resolved, data->hwnd, L".mp4");
                            resolved.clear();
                        }
                    }
                } else {
                    resolved = ResolveLocalImagePath(data->baseDir, resolved);
                }
                std::shared_ptr<MarkdownPreviewData::VideoPlayerState> vp;
                if (!resolved.empty()) {
                    auto& slot = data->videoCache[resolved];
                    if (!slot) {
                        slot = std::make_shared<MarkdownPreviewData::VideoPlayerState>();
                    }
                    slot->Init(data, resolved);
                    vp = slot;
                }

                int natW = (vp && vp->dispSrcW > 0) ? vp->dispSrcW : ((vp && vp->videoW > 0) ? vp->videoW : 480);
                int natH = (vp && vp->dispSrcH > 0) ? vp->dispSrcH : ((vp && vp->videoH > 0) ? vp->videoH : 270);
                int dispW = (block.videoReqW > 0) ? block.videoReqW : (std::min)(natW, bMaxW);
                if (dispW > bMaxW) dispW = bMaxW;
                int dispH = (block.videoReqH > 0) ? block.videoReqH : (natW > 0 ? (dispW * natH) / natW : 270);
                if (block.videoReqW > 0 && block.videoReqH > 0 && dispW < block.videoReqW && block.videoReqW > 0) {
                    dispH = (block.videoReqH * dispW) / block.videoReqW;
                }
                if (dispH > 480 && block.videoReqH == 0) {
                    dispW = (dispW * 480) / (std::max)(1, dispH);
                    dispH = 480;
                }
                curY += (std::max)(80, dispH) + 16;
                block.height = curY - block.y;
                break;
            }
            }
        }
    };

    computeBlocks(computeBlocks, data->blocks, 0);
    data->totalDocHeight = curY + 36;
}
