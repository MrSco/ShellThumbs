// SPDX-License-Identifier: MIT
// MarkdownLayout.hpp: DirectWrite text layout and geometry computation for Markdown blocks.
#pragma once

#include "MarkdownParser.hpp"
#include "../renderers/MathRenderer.hpp"

struct LayoutWordToken {
    std::wstring text;
    InlineSpan span;
    int width{0};
    int textWidth{0};
    int height{0};
    bool isNewline{false};
};

static std::wstring ResolveLocalImagePath(const std::wstring& baseDir, const std::wstring& rawPath) {
    if (rawPath.empty()) return L"";
    std::wstring p = rawPath;

    // Strip file:// URI prefix
    if (_wcsnicmp(p.c_str(), L"file:///", 8) == 0)
        p = p.substr(8);
    else if (_wcsnicmp(p.c_str(), L"file://localhost/", 17) == 0)
        p = p.substr(17);
    else if (_wcsnicmp(p.c_str(), L"file://", 7) == 0)
        p = p.substr(7);

    // Strip ?query and #fragment
    size_t qPos = p.find_first_of(L"?#");
    if (qPos != std::wstring::npos) p = p.substr(0, qPos);

    // Unescape %20 / %XX
    std::wstring unescaped;
    unescaped.reserve(p.size());
    for (size_t i = 0; i < p.size(); ++i) {
        if (p[i] == L'%' && i + 2 < p.size() && iswxdigit(p[i + 1]) && iswxdigit(p[i + 2])) {
            wchar_t hex[3] = {p[i + 1], p[i + 2], 0};
            unescaped.push_back(static_cast<wchar_t>(wcstol(hex, nullptr, 16)));
            i += 2;
        } else {
            unescaped.push_back(p[i] == L'/' ? L'\\' : p[i]);
        }
    }
    p = std::move(unescaped);

    while (p.size() >= 2 && p[0] == L'.' && p[1] == L'\\')
        p = p.substr(2);
    if (!p.empty() && p[0] == L'\\' && (p.size() < 2 || p[1] != L'\\')) {
        p = p.substr(1); // Treat repo-root "/assets/..." as relative to baseDir
    }

    if (!baseDir.empty() && PathIsRelativeW(p.c_str())) {
        wchar_t combined[MAX_PATH]{};
        PathCombineW(combined, baseDir.c_str(), p.c_str());
        wchar_t canon[MAX_PATH]{};
        std::wstring resolved = PathCanonicalizeW(canon, combined) ? std::wstring(canon) : std::wstring(combined);
        if (PathFileExistsW(resolved.c_str())) return resolved;

        // Probe parent (e.g. docs/README.md -> ../assets/...) or src/
        wchar_t altCombined[MAX_PATH]{};
        std::wstring parentRel = L"..\\" + p;
        PathCombineW(altCombined, baseDir.c_str(), parentRel.c_str());
        if (PathCanonicalizeW(canon, altCombined) && PathFileExistsW(canon)) return canon;

        std::wstring srcRel = L"src\\" + p;
        PathCombineW(altCombined, baseDir.c_str(), srcRel.c_str());
        if (PathCanonicalizeW(canon, altCombined) && PathFileExistsW(canon)) return canon;

        return resolved;
    }
    return p;
}

static std::vector<LayoutWordToken> TokenizeInlines(MarkdownPreviewData* data, const std::vector<InlineSpan>& inlines,
                                                    int maxW) {
    std::vector<LayoutWordToken> tokens;

    for (const auto& sp : inlines) {
        if (sp.text == L"\n") {
            LayoutWordToken tok;
            tok.isNewline = true;
            tokens.push_back(tok);
            continue;
        }

        if (sp.isImage) {
            LayoutWordToken tok;
            tok.span = sp;
            if (sp.isInlineImage) {
                int iw = sp.customW;
                int ih = sp.customH;

                // Query imageCache if already loaded/cached to get exact intrinsic width
                const std::wstring& effUrl = sp.EffectiveImageUrl(data->theme.isDark);
                if (!effUrl.empty()) {
                    std::wstring fullPath = effUrl;
                    bool isWeb = (fullPath.compare(0, 7, L"http://") == 0 || fullPath.compare(0, 8, L"https://") == 0);
                    if (isWeb) {
                        if (!ShouldLoadRemoteAsset(fullPath)) {
                            fullPath.clear();
                        } else {
                            std::wstring localCached = GetLocalCachePathForUrl(fullPath);
                            if (PathFileExistsW(localCached.c_str())) fullPath = localCached;
                        }
                    } else if (_wcsnicmp(fullPath.c_str(), L"data:image/", 11) == 0) {
                        // keep data URI intact
                    } else if (!data->baseDir.empty()) {
                        fullPath = ResolveLocalImagePath(data->baseDir, fullPath);
                    }
                    auto it = data->imageCache.find(fullPath);
                    if (it == data->imageCache.end() && data->dcTarget && PathFileExistsW(fullPath.c_str())) {
                        CachedImage ci =
                            LoadImageOrSvg(data->dcTarget.Get(), fullPath, (iw > 0 ? iw : 0), (ih > 0 ? ih : 0));
                        if (!ci.loadFailed && ci.d2dBitmap) {
                            data->imageCache[fullPath] = ci;
                            it = data->imageCache.find(fullPath);
                        }
                    }
                    if (it != data->imageCache.end() && it->second.width > 0 && it->second.height > 0) {
                        int natW = it->second.width;
                        int natH = it->second.height;
                        if (iw > 0 && ih > 0) {
                            // Explicit width & height preserved
                        } else if (iw > 0) {
                            ih = (int)roundf(iw * ((float)natH / (float)natW));
                        } else if (ih > 0) {
                            iw = (int)roundf(ih * ((float)natW / (float)natH));
                        } else {
                            ih = (natH <= 32) ? natH : 28;
                            iw = (int)roundf(ih * ((float)natW / (float)natH));
                        }
                    }
                }
                if (iw <= 0)
                    iw = (sp.customW > 0) ? sp.customW
                                          : ((sp.text.length() > 0) ? (int)(sp.text.length() * 8 + 36) : 90);
                if (ih <= 0) ih = (sp.customH > 0) ? sp.customH : 24;
                tok.width = iw + 6;
                tok.height = ih;
            } else {
                int iw = sp.customW;
                int ih = sp.customH;

                // Try to resolve image path and check imageCache for natural dimensions
                int natW = 0, natH = 0;
                const std::wstring& effUrl = sp.EffectiveImageUrl(data->theme.isDark);
                if (!effUrl.empty()) {
                    std::wstring fullPath = effUrl;
                    bool isWeb = (fullPath.compare(0, 7, L"http://") == 0 || fullPath.compare(0, 8, L"https://") == 0);
                    bool isDataUri = (_wcsnicmp(fullPath.c_str(), L"data:image/", 11) == 0);
                    if (isWeb) {
                        if (!ShouldLoadRemoteAsset(fullPath)) {
                            fullPath.clear();
                        } else {
                            std::wstring localCached = GetLocalCachePathForUrl(fullPath);
                            if (PathFileExistsW(localCached.c_str()))
                                fullPath = localCached;
                            else
                                fullPath.clear();
                        }
                    } else if (isDataUri) {
                        // keep data URI intact
                    } else if (!data->baseDir.empty()) {
                        fullPath = ResolveLocalImagePath(data->baseDir, fullPath);
                    }
                    if (!fullPath.empty()) {
                        auto it = data->imageCache.find(fullPath);
                        if (it != data->imageCache.end()) {
                            natW = it->second.width;
                            natH = it->second.height;
                        } else if (data->dcTarget && (isDataUri || PathFileExistsW(fullPath.c_str()))) {
                            CachedImage ci = LoadImageOrSvg(data->dcTarget.Get(), fullPath, 0, 0);
                            natW = ci.width;
                            natH = ci.height;
                            data->imageCache[fullPath] = ci;
                        }
                    }
                }

                if (natW > 0 && natH > 0) {
                    if (iw > 0 && ih > 0) {
                        tok.width = (std::min)(maxW, iw);
                        tok.height = ih;
                    } else if (iw > 0) {
                        tok.width = (std::min)(maxW, iw);
                        tok.height = (int)((float)tok.width * ((float)natH / (float)natW));
                    } else if (ih > 0) {
                        tok.height = ih;
                        tok.width = (std::min)(maxW, (int)((float)ih * ((float)natW / (float)natH)));
                    } else {
                        tok.width = (std::min)(maxW, natW);
                        tok.height = (int)((float)tok.width * ((float)natH / (float)natW));
                        if (tok.height > 450) {
                            tok.height = 450;
                            tok.width = (int)((float)tok.height * ((float)natW / (float)natH));
                        }
                    }
                } else {
                    // Image not loaded / missing: reserve exact placeholder pill height (30px)
                    tok.width = (std::min)(maxW, 360);
                    tok.height = 30;
                }
            }
            tokens.push_back(tok);
            continue;
        }

        if (sp.isMath) {
            LayoutWordToken tok;
            tok.span = sp;
            tok.text = sp.text;
            MeasureInlineMath(data, sp.text, tok.width, tok.height);
            tok.textWidth = tok.width;
            tokens.push_back(tok);
            continue;
        }

        if (sp.isCode) {
            LayoutWordToken tok;
            tok.span = sp;
            tok.text = sp.text;
            ComPtr<IDWriteTextLayout> tl;
            data->dwriteFactory->CreateTextLayout(tok.text.c_str(), (UINT32)tok.text.size(), data->fmtCode.Get(),
                                                  2000.0f, 100.0f, &tl);
            DWRITE_TEXT_METRICS tm{};
            if (tl) tl->GetMetrics(&tm);
            // Internal padding 16px (8 each side) + right margin 6px
            tok.width = (int)ceilf(tm.width) + 22;
            tok.textWidth = (int)ceilf(tm.width) + 16;
            tok.height = 22;
            tokens.push_back(tok);
            continue;
        }

        if (sp.isKbd) {
            LayoutWordToken tok;
            tok.span = sp;
            tok.text = sp.text;
            ComPtr<IDWriteTextLayout> tl;
            data->dwriteFactory->CreateTextLayout(tok.text.c_str(), (UINT32)tok.text.size(), data->fmtSmall.Get(),
                                                  2000.0f, 100.0f, &tl);
            DWRITE_TEXT_METRICS tm{};
            if (tl) tl->GetMetrics(&tm);
            tok.width = (int)ceilf(tm.width) + 20;
            tok.textWidth = (int)ceilf(tm.width) + 16;
            tok.height = 20;
            tokens.push_back(tok);
            continue;
        }

        // Normal inline text split into words
        std::wistringstream ws(sp.text);
        std::wstring word;
        IDWriteTextFormat* fmt = data->fmtBody.Get();
        if (sp.bold && sp.italic)
            fmt = data->fmtBodyBoldItalic.Get();
        else if (sp.bold)
            fmt = data->fmtBodyBold.Get();
        else if (sp.italic)
            fmt = data->fmtBodyItalic.Get();
        else if (sp.isSuperscript || sp.isSubscript)
            fmt = data->fmtSmall.Get();

        while (ws >> word) {
            std::wstring fullWord = word + L" ";
            ComPtr<IDWriteTextLayout> tl;
            data->dwriteFactory->CreateTextLayout(fullWord.c_str(), (UINT32)fullWord.size(), fmt, 4000.0f, 100.0f, &tl);
            DWRITE_TEXT_METRICS tm{};
            if (tl) tl->GetMetrics(&tm);
            int fullW = (int)ceilf(tm.widthIncludingTrailingWhitespace);
            if (maxW > 40 && fullW > maxW) {
                // Emergency-break long unbroken tokens (URLs, identifiers) across lines
                ComPtr<IDWriteTextLayout> wrapTl;
                data->dwriteFactory->CreateTextLayout(word.c_str(), (UINT32)word.size(), fmt, (float)maxW, 10000.0f,
                                                      &wrapTl);
                if (wrapTl) {
                    wrapTl->SetWordWrapping(DWRITE_WORD_WRAPPING_EMERGENCY_BREAK);
                    UINT32 lineCount = 0;
                    wrapTl->GetLineMetrics(nullptr, 0, &lineCount);
                    if (lineCount > 1) {
                        std::vector<DWRITE_LINE_METRICS> lms(lineCount);
                        if (SUCCEEDED(wrapTl->GetLineMetrics(lms.data(), lineCount, &lineCount))) {
                            size_t pos = 0;
                            for (UINT32 li = 0; li < lineCount && pos < word.size(); ++li) {
                                size_t len = (std::min)(static_cast<size_t>(lms[li].length), word.size() - pos);
                                if (len == 0) continue;
                                std::wstring chunk = word.substr(pos, len);
                                if (li + 1 == lineCount) chunk += L" ";
                                pos += len;

                                LayoutWordToken tok;
                                tok.span = sp;
                                tok.text = std::move(chunk);
                                ComPtr<IDWriteTextLayout> cTl;
                                data->dwriteFactory->CreateTextLayout(tok.text.c_str(), (UINT32)tok.text.size(), fmt,
                                                                      (float)maxW + 16.0f, 100.0f, &cTl);
                                DWRITE_TEXT_METRICS cTm{};
                                if (cTl) cTl->GetMetrics(&cTm);
                                tok.width = (int)ceilf(cTm.widthIncludingTrailingWhitespace);
                                tok.textWidth = (int)ceilf(cTm.width);
                                tok.height = 24;
                                tokens.push_back(std::move(tok));
                            }
                            continue;
                        }
                    }
                }
            }
            LayoutWordToken tok;
            tok.span = sp;
            tok.text = std::move(fullWord);
            tok.width = fullW;
            tok.textWidth = (int)ceilf(tm.width);
            tok.height = 24;
            tokens.push_back(std::move(tok));
        }
    }

    return tokens;
}

static int RenderInlinesD2D(MarkdownPreviewData* data, const std::vector<InlineSpan>& inlines, int startX, int startY,
                            int maxW, Align align, bool measureOnly) {
    if (inlines.empty()) return 24;

    std::vector<LayoutWordToken> tokens = TokenizeInlines(data, inlines, maxW);
    int lineHeight = 24;
    int curY = startY;

    size_t tokIdx = 0;
    while (tokIdx < tokens.size()) {
        std::vector<LayoutWordToken> lineTokens;
        int lineWidth = 0;

        while (tokIdx < tokens.size()) {
            if (tokens[tokIdx].isNewline) {
                tokIdx++;
                break;
            }
            if (tokens[tokIdx].span.isImage && !tokens[tokIdx].span.isInlineImage) {
                if (lineTokens.empty()) lineTokens.push_back(tokens[tokIdx++]);
                break;
            }
            if (!lineTokens.empty() && lineWidth + tokens[tokIdx].width > maxW) {
                break;
            }
            lineWidth += tokens[tokIdx].width;
            lineTokens.push_back(tokens[tokIdx++]);
        }

        if (lineTokens.empty()) {
            curY += lineHeight;
            continue;
        }

        int curLineHeight = lineHeight;
        for (const auto& lt : lineTokens) {
            curLineHeight = (std::max)(curLineHeight, lt.height);
        }

        int drawX = startX;
        if (align == Align::Center)
            drawX = startX + (maxW - lineWidth) / 2;
        else if (align == Align::Right)
            drawX = startX + (maxW - lineWidth);

        // Continuous Link Underline tracking
        bool hasStandaloneImage = false;
        bool inLink = false;
        int linkStartX = 0;
        int linkEndX = 0;
        int curLinkId = 0;

        auto flushUnderline = [&](int sX, int eX) {
            if (sX >= eX || !data->dcTarget) return;
            ComPtr<ID2D1SolidColorBrush> bUnderline;
            data->dcTarget->CreateSolidColorBrush(data->theme.linkD2D, &bUnderline);
            float ulY = (float)curY + (curLineHeight - 24) / 2.0f + 20.0f;
            data->dcTarget->DrawLine(D2D1::Point2F((float)sX, ulY), D2D1::Point2F((float)eX, ulY), bUnderline.Get(),
                                     1.0f);
        };

        for (size_t t = 0; t < lineTokens.size(); ++t) {
            const auto& tok = lineTokens[t];

            // Standalone large image
            if (tok.span.isImage && !tok.span.isInlineImage) {
                int imgW = tok.width;
                int imgH = tok.height;

                std::wstring fullPath = tok.span.EffectiveImageUrl(data->theme.isDark);
                bool isWeb = (fullPath.compare(0, 7, L"http://") == 0 || fullPath.compare(0, 8, L"https://") == 0);

                if (isWeb) {
                    if (!ShouldLoadRemoteAsset(fullPath)) {
                        fullPath.clear();
                    } else {
                        std::wstring localCached = GetLocalCachePathForUrl(fullPath);
                        if (PathFileExistsW(localCached.c_str())) {
                            fullPath = localCached;
                        } else {
                            DownloadUrlAsync(fullPath, data->hwnd);
                            fullPath.clear();
                        }
                    }
                } else if (_wcsnicmp(fullPath.c_str(), L"data:image/", 11) == 0) {
                    // keep data URI intact
                } else if (!data->baseDir.empty()) {
                    fullPath = ResolveLocalImagePath(data->baseDir, fullPath);
                }

                if (!measureOnly && data->dcTarget) {
                    ComPtr<ID2D1Bitmap> bmp;
                    int natW = 0, natH = 0;

                    if (!fullPath.empty()) {
                        auto it = data->imageCache.find(fullPath);
                        if (it != data->imageCache.end()) {
                            bmp = it->second.d2dBitmap;
                            natW = it->second.width;
                            natH = it->second.height;
                        } else {
                            CachedImage ci = LoadImageOrSvg(data->dcTarget.Get(), fullPath, imgW, imgH);
                            bmp = ci.d2dBitmap;
                            natW = ci.width;
                            natH = ci.height;
                            data->imageCache[fullPath] = ci;
                        }
                    }

                    if (bmp && natW > 0 && natH > 0) {
                        float aspect = (float)natW / (float)natH;
                        if (tok.span.customW > 0 && tok.span.customH > 0) {
                            imgW = (std::min)(maxW, tok.span.customW);
                            imgH = tok.span.customH;
                        } else if (tok.span.customW > 0) {
                            imgW = (std::min)(maxW, tok.span.customW);
                            imgH = (int)((float)imgW / aspect);
                        } else if (tok.span.customH > 0) {
                            imgH = tok.span.customH;
                            imgW = (int)((float)imgH * aspect);
                            if (imgW > maxW) {
                                imgW = maxW;
                                imgH = (int)((float)imgW / aspect);
                            }
                        } else {
                            imgW = (std::min)(maxW, natW);
                            imgH = (int)((float)imgW / aspect);
                            if (imgH > 450) {
                                imgH = 450;
                                imgW = (int)(imgH * aspect);
                            }
                        }
                        int imgDrawX = (align == Align::Center) ? (startX + (maxW - imgW) / 2) : drawX;
                        D2D1_RECT_F dstR =
                            D2D1::RectF((float)imgDrawX, (float)curY, (float)(imgDrawX + imgW), (float)(curY + imgH));
                        data->dcTarget->DrawBitmap(bmp.Get(), &dstR, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);

                        if (tok.span.isLink && !tok.span.linkUrl.empty()) {
                            LinkHitTarget target;
                            target.bounds = {imgDrawX, curY, imgDrawX + imgW, curY + imgH};
                            target.url = tok.span.linkUrl;
                            target.linkId = tok.span.linkId;
                            data->linkTargets.push_back(target);
                        }
                    } else {
                        // Compact broken-image placeholder using embedded fallback.webp icon + alt text
                        std::wstring label = tok.span.text.empty() ? L"Image" : tok.span.text;
                        int textW = 60;
                        if (data->dwriteFactory && data->fmtSmall) {
                            ComPtr<IDWriteTextLayout> phTl;
                            data->dwriteFactory->CreateTextLayout(label.c_str(), (UINT32)label.size(),
                                                                  data->fmtSmall.Get(),
                                                                  (float)(std::max)(80, maxW - 44), 28.0f, &phTl);
                            if (phTl) {
                                DWRITE_TEXT_METRICS phTm{};
                                phTl->GetMetrics(&phTm);
                                textW = (int)ceilf(phTm.width);
                            }
                        }
                        int phW = (std::min)(maxW, (std::max)(72, 10 + 18 + 6 + textW + 10));
                        int phH = 28;
                        int phDrawX = (align == Align::Center) ? (startX + (maxW - phW) / 2) : drawX;
                        D2D1_ROUNDED_RECT rr{D2D1::RectF((float)phDrawX + 0.5f, (float)curY + 0.5f,
                                                         (float)(phDrawX + phW) - 0.5f, (float)(curY + phH) - 0.5f),
                                             4.0f, 4.0f};
                        ComPtr<ID2D1SolidColorBrush> bBg, bBrd, bTxt;
                        data->dcTarget->CreateSolidColorBrush(data->theme.tableHeaderBgD2D, &bBg);
                        data->dcTarget->CreateSolidColorBrush(data->theme.borderD2D, &bBrd);
                        data->dcTarget->CreateSolidColorBrush(data->theme.textSecondaryD2D, &bTxt);
                        data->dcTarget->FillRoundedRectangle(&rr, bBg.Get());
                        data->dcTarget->DrawRoundedRectangle(&rr, bBrd.Get(), 1.0f);

                        if (!data->brokenImageBitmap) {
                            data->brokenImageBitmap = LoadBrokenImageFallbackBitmap(data->dcTarget.Get());
                        }
                        float ix = (float)(phDrawX + 8);
                        float iy = (float)curY + 5.0f;
                        if (data->brokenImageBitmap) {
                            D2D1_RECT_F icoRect = D2D1::RectF(ix, iy, ix + 18.0f, iy + 18.0f);
                            data->dcTarget->DrawBitmap(data->brokenImageBitmap.Get(), icoRect, 1.0f,
                                                       D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                        } else {
                            D2D1_RECT_F iconBox = D2D1::RectF(ix + 1.0f, iy + 2.0f, ix + 16.0f, iy + 15.0f);
                            data->dcTarget->DrawRectangle(iconBox, bTxt.Get(), 1.1f);
                            data->dcTarget->DrawLine(D2D1::Point2F(ix, iy + 15.5f),
                                                     D2D1::Point2F(ix + 17.0f, iy + 1.5f), bBrd.Get(), 1.5f);
                        }

                        D2D1_RECT_F txtR = D2D1::RectF((float)(phDrawX + 32), (float)curY, (float)(phDrawX + phW - 8),
                                                       (float)(curY + phH));
                        data->dcTarget->DrawText(label.c_str(), (UINT32)label.size(), data->fmtSmall.Get(), &txtR,
                                                 bTxt.Get());
                        imgH = phH;
                    }
                }
                curY += imgH + 12;
                hasStandaloneImage = true;
                continue;
            }

            // Inline Image (e.g. 25x25 / 30x30 emoji/badge)
            if (tok.span.isImage && tok.span.isInlineImage) {
                int imgW = tok.span.customW;
                int imgH = tok.span.customH;

                std::wstring fullPath = tok.span.EffectiveImageUrl(data->theme.isDark);
                bool isWeb = (fullPath.compare(0, 7, L"http://") == 0 || fullPath.compare(0, 8, L"https://") == 0);
                if (isWeb) {
                    std::wstring localCached = GetLocalCachePathForUrl(fullPath);
                    if (PathFileExistsW(localCached.c_str()))
                        fullPath = localCached;
                    else {
                        DownloadUrlAsync(fullPath, data->hwnd);
                        fullPath.clear();
                    }
                } else if (_wcsnicmp(fullPath.c_str(), L"data:image/", 11) == 0) {
                    // keep data URI intact
                } else if (!data->baseDir.empty()) {
                    fullPath = ResolveLocalImagePath(data->baseDir, fullPath);
                }

                if (!measureOnly && data->dcTarget) {
                    ComPtr<ID2D1Bitmap> bmp;
                    int natW = 0, natH = 0;
                    if (!fullPath.empty()) {
                        auto it = data->imageCache.find(fullPath);
                        if (it != data->imageCache.end()) {
                            bmp = it->second.d2dBitmap;
                            natW = it->second.width;
                            natH = it->second.height;
                        } else {
                            CachedImage ci = LoadImageOrSvg(data->dcTarget.Get(), fullPath, (imgW > 0 ? imgW : 0),
                                                            (imgH > 0 ? imgH : 0));
                            bmp = ci.d2dBitmap;
                            natW = ci.width;
                            natH = ci.height;
                            data->imageCache[fullPath] = ci;
                        }
                    }

                    int drawW = imgW;
                    int drawH = imgH;
                    if (drawW > 0 && drawH > 0) {
                        // User specified explicit width and height - NEVER overwrite with native dimensions!
                    } else if (natW > 0 && natH > 0) {
                        drawH = (natH <= 32) ? natH : 28;
                        drawW = (int)roundf(drawH * ((float)natW / (float)natH));
                    } else if (drawW > 0) {
                        if (natW > 0 && natH > 0)
                            drawH = (int)roundf(drawW * ((float)natH / (float)natW));
                        else
                            drawH = drawW;
                    } else if (drawH > 0) {
                        if (natW > 0 && natH > 0)
                            drawW = (int)roundf(drawH * ((float)natW / (float)natH));
                        else
                            drawW = drawH;
                    } else {
                        drawH = 24;
                        drawW = (tok.span.text.length() > 0) ? (int)(tok.span.text.length() * 8 + 36) : 90;
                    }

                    float iy = (float)curY + (curLineHeight - drawH) / 2.0f;
                    if (bmp) {
                        D2D1_RECT_F dstR = D2D1::RectF((float)(drawX + 3), iy, (float)(drawX + 3 + drawW), iy + drawH);
                        data->dcTarget->DrawBitmap(bmp.Get(), &dstR, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);

                        if (tok.span.isLink && !tok.span.linkUrl.empty()) {
                            LinkHitTarget target;
                            target.bounds = {drawX + 3, (int)iy, drawX + 3 + drawW, (int)(iy + drawH)};
                            target.url = tok.span.linkUrl;
                            target.linkId = tok.span.linkId;
                            data->linkTargets.push_back(target);
                        }
                    } else {
                        // Compact inline badge pill placeholder
                        int phW = (drawW > 0) ? drawW : (imgW > 0 ? imgW : 40);
                        int phH = (drawH > 0) ? drawH : (imgH > 0 ? imgH : 20);
                        D2D1_ROUNDED_RECT rr{D2D1::RectF((float)(drawX + 3) + 0.5f, iy + 0.5f,
                                                         (float)(drawX + 3 + phW) - 0.5f, iy + phH - 0.5f),
                                             3.0f, 3.0f};
                        ComPtr<ID2D1SolidColorBrush> bBg, bBrd, bTxt;
                        data->dcTarget->CreateSolidColorBrush(data->theme.tableHeaderBgD2D, &bBg);
                        data->dcTarget->CreateSolidColorBrush(data->theme.borderD2D, &bBrd);
                        data->dcTarget->CreateSolidColorBrush(data->theme.textSecondaryD2D, &bTxt);
                        data->dcTarget->FillRoundedRectangle(&rr, bBg.Get());
                        data->dcTarget->DrawRoundedRectangle(&rr, bBrd.Get(), 1.0f);

                        std::wstring label = tok.span.text.empty() ? L"Badge" : tok.span.text;
                        D2D1_RECT_F txtR = D2D1::RectF((float)(drawX + 7), iy, (float)(drawX + 3 + phW - 4), iy + phH);
                        data->dcTarget->DrawText(label.c_str(), (UINT32)label.size(), data->fmtSmall.Get(), &txtR,
                                                 bTxt.Get());

                        if (tok.span.isLink && !tok.span.linkUrl.empty()) {
                            LinkHitTarget target;
                            target.bounds = {drawX + 3, (int)iy, drawX + 3 + phW, (int)(iy + phH)};
                            target.url = tok.span.linkUrl;
                            target.linkId = tok.span.linkId;
                            data->linkTargets.push_back(target);
                        }
                    }
                }
                drawX += tok.width;
                continue;
            }

            // Inline Math
            if (tok.span.isMath) {
                if (!measureOnly && data->dcTarget) {
                    int baselineY = curY + (curLineHeight - 24) / 2 + 17;
                    RenderInlineMath(data, tok.span.text, drawX, baselineY);
                }
                drawX += tok.width;
                continue;
            }

            // Inline Code / Kbd Pill Box
            if (tok.span.isCode || tok.span.isKbd) {
                if (!measureOnly && data->dcTarget) {
                    int pillW = tok.width - 6; // 6px right margin
                    int pillH = 20;
                    int pillY = curY + (curLineHeight - pillH) / 2;
                    D2D1_ROUNDED_RECT rr{D2D1::RectF((float)drawX + 0.5f, (float)pillY + 0.5f,
                                                     (float)(drawX + pillW) - 0.5f, (float)(pillY + pillH) - 0.5f),
                                         4.0f, 4.0f};
                    ComPtr<ID2D1SolidColorBrush> bBg, bBrd, bTxt;

                    if (tok.span.isCode) {
                        data->dcTarget->CreateSolidColorBrush(data->theme.inlineCodeBgD2D, &bBg);
                        data->dcTarget->CreateSolidColorBrush(data->theme.inlineCodeBorderD2D, &bBrd);
                        data->dcTarget->CreateSolidColorBrush(data->theme.inlineCodeTextD2D, &bTxt);
                    } else {
                        data->dcTarget->CreateSolidColorBrush(data->theme.kbdBgD2D, &bBg);
                        data->dcTarget->CreateSolidColorBrush(data->theme.kbdBorderD2D, &bBrd);
                        data->dcTarget->CreateSolidColorBrush(data->theme.kbdTextD2D, &bTxt);
                    }

                    data->dcTarget->FillRoundedRectangle(&rr, bBg.Get());
                    if (!tok.span.isCode) {
                        data->dcTarget->DrawRoundedRectangle(&rr, bBrd.Get(), 1.0f);
                    }

                    ComPtr<IDWriteTextLayout> tl;
                    data->dwriteFactory->CreateTextLayout(tok.text.c_str(), (UINT32)tok.text.size(),
                                                          tok.span.isCode ? data->fmtCode.Get() : data->fmtSmall.Get(),
                                                          (float)pillW, (float)pillH, &tl);
                    if (tl) {
                        tl->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                        tl->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                        tl->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                        tl->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                        tl->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
                        data->dcTarget->DrawTextLayout(D2D1::Point2F((float)drawX, (float)pillY), tl.Get(), bTxt.Get(),
                                                       D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
                    }
                }
                drawX += tok.width;
                continue;
            }

            // Normal text
            IDWriteTextFormat* fmt = data->fmtBody.Get();
            if (tok.span.bold && tok.span.italic)
                fmt = data->fmtBodyBoldItalic.Get();
            else if (tok.span.bold)
                fmt = data->fmtBodyBold.Get();
            else if (tok.span.italic)
                fmt = data->fmtBodyItalic.Get();
            else if (tok.span.isSuperscript || tok.span.isSubscript)
                fmt = data->fmtSmall.Get();

            D2D1_COLOR_F textColor = data->theme.textPrimaryD2D;
            if (tok.span.hasCustomColor)
                textColor = ColorRefToD2D(tok.span.customColor);
            else if (tok.span.isLink)
                textColor = data->theme.linkD2D;

            int textY = curY + (curLineHeight - 24) / 2;
            if (tok.span.isSuperscript)
                textY -= 4;
            else if (tok.span.isSubscript)
                textY += 4;

            if (!measureOnly && data->dcTarget) {
                if (tok.span.isMark && !(t > 0 && lineTokens[t - 1].span.isMark)) {
                    int totalMarkW = 0;
                    size_t endIdx = t;
                    while (endIdx + 1 < lineTokens.size() && lineTokens[endIdx + 1].span.isMark) {
                        totalMarkW += lineTokens[endIdx].width;
                        endIdx++;
                    }
                    totalMarkW +=
                        (lineTokens[endIdx].textWidth > 0) ? lineTokens[endIdx].textWidth : lineTokens[endIdx].width;
                    D2D1_COLOR_F markBg = data->theme.isDark ? D2D1::ColorF(0.95f, 0.80f, 0.20f, 0.28f)
                                                             : D2D1::ColorF(1.0f, 0.92f, 0.23f, 0.55f);
                    ComPtr<ID2D1SolidColorBrush> bMark;
                    data->dcTarget->CreateSolidColorBrush(markBg, &bMark);
                    D2D1_ROUNDED_RECT markR{D2D1::RectF((float)drawX - 1.5f, (float)textY + 2.0f,
                                                        (float)(drawX + totalMarkW) + 1.5f, (float)(textY + 22)),
                                            3.0f, 3.0f};
                    data->dcTarget->FillRoundedRectangle(&markR, bMark.Get());
                }

                ComPtr<ID2D1SolidColorBrush> bTxt, bLink;
                data->dcTarget->CreateSolidColorBrush(textColor, &bTxt);
                data->dcTarget->CreateSolidColorBrush(data->theme.linkD2D, &bLink);

                ComPtr<IDWriteTextLayout> tl;
                data->dwriteFactory->CreateTextLayout(tok.text.c_str(), (UINT32)tok.text.size(), fmt,
                                                      (float)(std::max)(1, tok.width + 4), (float)lineHeight, &tl);
                if (tl) {
                    tl->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                    tl->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
                    data->dcTarget->DrawTextLayout(D2D1::Point2F((float)drawX, (float)textY), tl.Get(), bTxt.Get(),
                                                   D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
                } else {
                    D2D1_RECT_F txtR = D2D1::RectF((float)drawX, (float)textY, (float)(drawX + tok.width),
                                                   (float)(textY + lineHeight));
                    data->dcTarget->DrawText(tok.text.c_str(), (UINT32)tok.text.size(), fmt, &txtR, bTxt.Get(),
                                             D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
                }

                if (tok.span.strikethrough) {
                    int strikeW = (tok.textWidth > 0) ? tok.textWidth : tok.width;
                    float strikeY = (float)textY + 11.5f;
                    data->dcTarget->DrawLine(D2D1::Point2F((float)drawX, strikeY),
                                             D2D1::Point2F((float)(drawX + strikeW), strikeY), bTxt.Get(), 1.2f);
                }

                if (tok.span.isAbbr) {
                    int abbrW = (tok.textWidth > 0) ? tok.textWidth : tok.width;
                    float abbrY = (float)textY + 20.5f;
                    for (int dx = 0; dx < abbrW; dx += 4) {
                        data->dcTarget->DrawLine(D2D1::Point2F((float)(drawX + dx), abbrY),
                                                 D2D1::Point2F((float)(std::min)(drawX + abbrW, drawX + dx + 2), abbrY),
                                                 bTxt.Get(), 1.0f);
                    }
                    if (!tok.span.abbrTitle.empty()) {
                        LinkHitTarget at;
                        at.bounds = {drawX, curY, drawX + abbrW, curY + lineHeight};
                        at.url = tok.span.abbrTitle;
                        data->abbrTargets.push_back(std::move(at));
                    }
                }

                // Register Link Hit Target for interactive hover & click
                if (tok.span.isLink && !tok.span.linkUrl.empty()) {
                    LinkHitTarget target;
                    target.bounds = {drawX, curY, drawX + tok.width, curY + lineHeight};
                    target.url = tok.span.linkUrl;
                    target.linkId = tok.span.linkId;
                    data->linkTargets.push_back(target);
                }

                // Handle Link Tracking & Continuous Underline: Underline when hovered or explicit <u> tag
                bool shouldUnderline = tok.span.underline || (tok.span.isLink && tok.span.linkId > 0 &&
                                                              tok.span.linkId == data->hoveredLinkId);
                int tokActualW = (tok.textWidth > 0) ? tok.textWidth : tok.width;
                bool nextIsSameLink = (t + 1 < lineTokens.size() && lineTokens[t + 1].span.isLink &&
                                       lineTokens[t + 1].span.linkId == tok.span.linkId);
                int segEndX = nextIsSameLink ? (drawX + tok.width) : (drawX + tokActualW);

                if (shouldUnderline) {
                    if (!inLink) {
                        inLink = true;
                        linkStartX = drawX;
                        linkEndX = segEndX;
                        curLinkId = tok.span.linkId;
                    } else if (tok.span.linkId == curLinkId) {
                        linkEndX = segEndX;
                    } else {
                        if (!measureOnly && data->dcTarget) {
                            flushUnderline(linkStartX, linkEndX);
                        }
                        linkStartX = drawX;
                        linkEndX = segEndX;
                        curLinkId = tok.span.linkId;
                    }
                } else if (inLink) {
                    if (!measureOnly && data->dcTarget) {
                        flushUnderline(linkStartX, linkEndX);
                    }
                    inLink = false;
                }
            }

            drawX += tok.width;
        }

        if (inLink && !measureOnly && data->dcTarget) {
            flushUnderline(linkStartX, linkEndX);
            inLink = false;
        }

        if (!hasStandaloneImage) {
            curY += curLineHeight + 4;
        }
    }

    return curY - startY;
}

static int MeasureInlinesWidth(MarkdownPreviewData* data, const std::vector<InlineSpan>& inlines,
                               int maxImageW = 2000) {
    if (inlines.empty()) return 0;
    std::vector<LayoutWordToken> tokens = TokenizeInlines(data, inlines, 2000);
    int maxW = 0;
    int curW = 0;
    for (const auto& tok : tokens) {
        if (tok.isNewline) {
            maxW = (std::max)(maxW, curW);
            curW = 0;
        } else {
            int w = tok.width;
            if (tok.span.isImage && !tok.span.isInlineImage) {
                w = (std::min)(w, maxImageW);
            }
            curW += w;
        }
    }
    return (std::max)(maxW, curW);
}
