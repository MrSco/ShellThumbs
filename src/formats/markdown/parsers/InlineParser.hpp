// SPDX-License-Identifier: MIT
// InlineParser.hpp: Inline Markdown parser (links, images, HTML tags, abbreviations, bold/italic/code).
#pragma once

#include "../MarkdownTypes.h"
#include "MediaLoader.hpp"
#include <atomic>

static COLORREF ParseColorString(const std::wstring& colorStr, COLORREF fallback) {
    if (colorStr.empty()) return fallback;
    size_t start = colorStr.find_first_not_of(L" \t");
    if (start == std::wstring::npos) return fallback;
    size_t end = colorStr.find_last_not_of(L" \t;\"'");
    if (end < start) return fallback;
    std::wstring s = colorStr.substr(start, end - start + 1);

    if (s[0] == L'#') {
        if (s.size() == 7) {
            wchar_t* endP = nullptr;
            unsigned long hex = wcstoul(s.c_str() + 1, &endP, 16);
            BYTE r = (BYTE)((hex >> 16) & 0xFF);
            BYTE g = (BYTE)((hex >> 8) & 0xFF);
            BYTE b = (BYTE)(hex & 0xFF);
            return RGB(r, g, b);
        } else if (s.size() == 4) {
            wchar_t hexStr[7] = {s[1], s[1], s[2], s[2], s[3], s[3], 0};
            wchar_t* endP = nullptr;
            unsigned long hex = wcstoul(hexStr, &endP, 16);
            BYTE r = (BYTE)((hex >> 16) & 0xFF);
            BYTE g = (BYTE)((hex >> 8) & 0xFF);
            BYTE b = (BYTE)(hex & 0xFF);
            return RGB(r, g, b);
        }
    }
    if (s.compare(0, 4, L"rgb(") == 0 || s.compare(0, 4, L"RGB(") == 0) {
        int r = 0, g = 0, b = 0;
        swscanf_s(s.c_str() + 4, L"%d,%d,%d", &r, &g, &b);
        return RGB((BYTE)r, (BYTE)g, (BYTE)b);
    }
    if (_wcsicmp(s.c_str(), L"red") == 0) return RGB(235, 75, 75);
    if (_wcsicmp(s.c_str(), L"green") == 0) return RGB(80, 200, 120);
    if (_wcsicmp(s.c_str(), L"blue") == 0) return RGB(96, 205, 255);
    if (_wcsicmp(s.c_str(), L"yellow") == 0) return RGB(255, 215, 0);
    if (_wcsicmp(s.c_str(), L"orange") == 0) return RGB(255, 170, 50);
    if (_wcsicmp(s.c_str(), L"purple") == 0) return RGB(180, 120, 250);
    if (_wcsicmp(s.c_str(), L"cyan") == 0) return RGB(0, 220, 220);
    if (_wcsicmp(s.c_str(), L"magenta") == 0) return RGB(230, 80, 200);
    if (_wcsicmp(s.c_str(), L"white") == 0) return RGB(255, 255, 255);
    if (_wcsicmp(s.c_str(), L"black") == 0) return RGB(0, 0, 0);
    if (_wcsicmp(s.c_str(), L"gray") == 0 || _wcsicmp(s.c_str(), L"grey") == 0) return RGB(160, 160, 160);
    return fallback;
}

static std::unordered_map<std::wstring, std::wstring>& GetRefLinkMap() {
    static std::unordered_map<std::wstring, std::wstring> s_refs;
    return s_refs;
}

static std::wstring ToLowerAsciiW(const std::wstring& s) {
    std::wstring out = s;
    for (wchar_t& c : out) {
        if (c >= L'A' && c <= L'Z') c = static_cast<wchar_t>(c + 32);
    }
    return out;
}

static std::vector<InlineSpan>
ParseInlines(const std::wstring& text, bool parentBold = false, bool parentItalic = false, bool parentUnderline = false,
             bool parentLink = false, const std::wstring& parentUrl = L"", int parentLinkId = 0, bool parentSup = false,
             bool parentSub = false, bool parentHasCol = false, COLORREF parentCol = 0, bool parentStrike = false) {
    static std::atomic<int> s_linkIdCounter{1};
    std::vector<InlineSpan> spans;
    size_t i = 0;
    size_t n = text.size();
    std::wstring curRun;

    auto flushRun = [&]() {
        if (!curRun.empty()) {
            InlineSpan sp;
            sp.text = UnescapeHtmlEntities(curRun);
            sp.bold = parentBold;
            sp.italic = parentItalic;
            sp.underline = parentUnderline;
            sp.strikethrough = parentStrike;
            sp.isLink = parentLink;
            sp.linkUrl = parentUrl;
            sp.linkId = parentLinkId;
            sp.isSuperscript = parentSup;
            sp.isSubscript = parentSub;
            sp.hasCustomColor = parentHasCol;
            sp.customColor = parentCol;
            spans.push_back(sp);
            curRun.clear();
        }
    };

    while (i < n) {
        // Line break tags
        if (text.compare(i, 4, L"<br>") == 0 || text.compare(i, 4, L"<BR>") == 0) {
            flushRun();
            InlineSpan sp;
            sp.text = L"\n";
            spans.push_back(sp);
            i += 4;
            continue;
        }
        if (text.compare(i, 5, L"<br/>") == 0 || text.compare(i, 5, L"<BR/>") == 0) {
            flushRun();
            InlineSpan sp;
            sp.text = L"\n";
            spans.push_back(sp);
            i += 5;
            continue;
        }
        if (text.compare(i, 6, L"<br />") == 0 || text.compare(i, 6, L"<BR />") == 0) {
            flushRun();
            InlineSpan sp;
            sp.text = L"\n";
            spans.push_back(sp);
            i += 6;
            continue;
        }

        // Markdown Image: ![alt](url "title"), ![alt][ref], ![alt][]
        if (text[i] == L'!' && i + 1 < n && text[i + 1] == L'[') {
            size_t closeBracket = text.find(L']', i + 2);
            if (closeBracket != std::wstring::npos) {
                std::wstring alt = text.substr(i + 2, closeBracket - i - 2);
                std::wstring url;
                size_t nextIdx = 0;

                if (closeBracket + 1 < n && text[closeBracket + 1] == L'(') {
                    size_t closeParen = text.find(L')', closeBracket + 2);
                    if (closeParen != std::wstring::npos) {
                        url = text.substr(closeBracket + 2, closeParen - closeBracket - 2);
                        // Trim leading/trailing whitespace and optional "title" / 'title' (unless data: URI)
                        size_t us = url.find_first_not_of(L" \t");
                        if (us != std::wstring::npos) url = url.substr(us);
                        if (_wcsnicmp(url.c_str(), L"data:", 5) != 0) {
                            size_t spPos = url.find_first_of(L" \t");
                            if (spPos != std::wstring::npos) url = url.substr(0, spPos);
                        }
                        if (url.size() >= 2 && url.front() == L'<' && url.back() == L'>') {
                            url = url.substr(1, url.size() - 2);
                        }
                        nextIdx = closeParen + 1;
                    }
                } else if (closeBracket + 1 < n && text[closeBracket + 1] == L'[') {
                    size_t closeRef = text.find(L']', closeBracket + 2);
                    if (closeRef != std::wstring::npos) {
                        std::wstring refKey = text.substr(closeBracket + 2, closeRef - closeBracket - 2);
                        if (refKey.empty()) refKey = alt;
                        auto it = GetRefLinkMap().find(ToLowerAsciiW(refKey));
                        if (it != GetRefLinkMap().end()) {
                            url = it->second;
                            nextIdx = closeRef + 1;
                        }
                    }
                }

                if (nextIdx > 0 && !url.empty()) {
                    flushRun();
                    InlineSpan sp;
                    sp.isImage = true;
                    sp.text = alt;
                    sp.imageUrl = url;
                    sp.isLink = parentLink;
                    sp.linkUrl = parentUrl;
                    sp.linkId = parentLinkId;
                    bool isBadgeUrl =
                        (url.find(L"shields.io") != std::wstring::npos || url.find(L"badge") != std::wstring::npos ||
                         url.find(L"badgen.net") != std::wstring::npos);
                    if (isBadgeUrl) {
                        sp.isInlineImage = true;
                    }
                    spans.push_back(sp);
                    i = nextIdx;
                    continue;
                }
            }
        }

        // HTML Image: <img ... /> or <img ... >
        if (text.compare(i, 4, L"<img") == 0 || text.compare(i, 4, L"<IMG") == 0) {
            size_t tagEnd = text.find(L'>', i + 4);
            if (tagEnd != std::wstring::npos) {
                flushRun();
                std::wstring imgTag = text.substr(i, tagEnd - i + 1);
                std::wstring srcUrl;
                size_t sPos = imgTag.find(L"src=\"");
                if (sPos != std::wstring::npos) {
                    size_t sEnd = imgTag.find(L'\"', sPos + 5);
                    if (sEnd != std::wstring::npos) srcUrl = imgTag.substr(sPos + 5, sEnd - sPos - 5);
                } else {
                    sPos = imgTag.find(L"src=\'");
                    if (sPos != std::wstring::npos) {
                        size_t sEnd = imgTag.find(L'\'', sPos + 5);
                        if (sEnd != std::wstring::npos) srcUrl = imgTag.substr(sPos + 5, sEnd - sPos - 5);
                    }
                }
                for (size_t amp = 0; (amp = srcUrl.find(L"&amp;", amp)) != std::wstring::npos;) {
                    srcUrl.replace(amp, 5, L"&");
                }

                auto parseImgDim = [&](const std::wstring& tag, const wchar_t* name) -> int {
                    size_t p = 0;
                    size_t nlen = wcslen(name);
                    while ((p = tag.find(name, p)) != std::wstring::npos) {
                        if (p > 0 && iswalnum(tag[p - 1])) {
                            p += nlen;
                            continue;
                        }
                        size_t eq = p + nlen;
                        while (eq < tag.size() && iswspace(tag[eq]))
                            eq++;
                        if (eq < tag.size() && tag[eq] == L'=') {
                            size_t val = eq + 1;
                            while (val < tag.size() && iswspace(tag[val]))
                                val++;
                            if (val < tag.size() && (tag[val] == L'\"' || tag[val] == L'\'')) val++;
                            return _wtoi(tag.substr(val).c_str());
                        }
                        p += nlen;
                    }
                    return 0;
                };

                int cW = parseImgDim(imgTag, L"width");
                int cH = parseImgDim(imgTag, L"height");

                std::wstring altText;
                size_t aPos = imgTag.find(L"alt=\"");
                if (aPos != std::wstring::npos) {
                    size_t aEnd = imgTag.find(L'\"', aPos + 5);
                    if (aEnd != std::wstring::npos) altText = imgTag.substr(aPos + 5, aEnd - aPos - 5);
                }

                if (!srcUrl.empty()) {
                    InlineSpan sp;
                    sp.isImage = true;
                    sp.imageUrl = srcUrl;
                    sp.text = altText;
                    sp.customW = cW;
                    sp.customH = cH;
                    sp.isLink = parentLink;
                    sp.linkUrl = parentUrl;
                    sp.linkId = parentLinkId;
                    bool isBadgeUrl = (srcUrl.find(L"shields.io") != std::wstring::npos ||
                                       srcUrl.find(L"badge") != std::wstring::npos ||
                                       srcUrl.find(L"badgen.net") != std::wstring::npos);
                    // An image is inline ONLY if small dimensions <= 80px are explicitly specified,
                    // or it is a known badge/shield URL.
                    // Large images or images with no dimensions (banners like winui_banner.svg or winui3.webp) are NOT
                    // inline images!
                    if ((cH > 0 && cH <= 80) || (cW > 0 && cW <= 80)) {
                        sp.isInlineImage = true;
                    } else if (isBadgeUrl && (cH == 0 || cH <= 80)) {
                        sp.isInlineImage = true;
                    } else {
                        sp.isInlineImage = false;
                    }
                    spans.push_back(sp);
                }
                i = tagEnd + 1;
                continue;
            }
        }

        // Markdown Link: [text](url), [text][ref], [text][], or [ref] (supports nested ![img](url))
        if (text[i] == L'[') {
            size_t closeBracket = std::wstring::npos;
            int depth = 1;
            for (size_t k = i + 1; k < n; ++k) {
                if (text[k] == L'\\' && k + 1 < n) {
                    k++;
                    continue;
                }
                if (text[k] == L'[')
                    depth++;
                else if (text[k] == L']') {
                    depth--;
                    if (depth == 0) {
                        closeBracket = k;
                        break;
                    }
                }
            }
            if (closeBracket != std::wstring::npos && closeBracket + 1 < n && text[closeBracket + 1] == L'(') {
                size_t closeParen = text.find(L')', closeBracket + 2);
                if (closeParen != std::wstring::npos) {
                    flushRun();
                    int linkId = s_linkIdCounter++;
                    std::wstring linkText = text.substr(i + 1, closeBracket - i - 1);
                    std::wstring linkUrl = text.substr(closeBracket + 2, closeParen - closeBracket - 2);
                    auto inner = ParseInlines(linkText, parentBold, parentItalic, parentUnderline, true, linkUrl,
                                              linkId, parentSup, parentSub, parentHasCol, parentCol);
                    spans.insert(spans.end(), inner.begin(), inner.end());
                    i = closeParen + 1;
                    continue;
                }
            } else if (closeBracket != std::wstring::npos && closeBracket + 1 < n && text[closeBracket + 1] == L'[') {
                size_t closeRef = text.find(L']', closeBracket + 2);
                if (closeRef != std::wstring::npos) {
                    std::wstring linkText = text.substr(i + 1, closeBracket - i - 1);
                    std::wstring refKey = text.substr(closeBracket + 2, closeRef - closeBracket - 2);
                    if (refKey.empty()) refKey = linkText;
                    auto it = GetRefLinkMap().find(ToLowerAsciiW(refKey));
                    if (it != GetRefLinkMap().end()) {
                        flushRun();
                        int linkId = s_linkIdCounter++;
                        auto inner = ParseInlines(linkText, parentBold, parentItalic, parentUnderline, true, it->second,
                                                  linkId, parentSup, parentSub, parentHasCol, parentCol);
                        spans.insert(spans.end(), inner.begin(), inner.end());
                        i = closeRef + 1;
                        continue;
                    }
                }
            } else if (closeBracket != std::wstring::npos) {
                std::wstring linkText = text.substr(i + 1, closeBracket - i - 1);
                auto it = GetRefLinkMap().find(ToLowerAsciiW(linkText));
                if (it != GetRefLinkMap().end()) {
                    flushRun();
                    int linkId = s_linkIdCounter++;
                    auto inner = ParseInlines(linkText, parentBold, parentItalic, parentUnderline, true, it->second,
                                              linkId, parentSup, parentSub, parentHasCol, parentCol);
                    spans.insert(spans.end(), inner.begin(), inner.end());
                    i = closeBracket + 1;
                    continue;
                }
            }
        }

        // HTML Link: <a href="...">...</a>
        if (text.compare(i, 3, L"<a ") == 0 || text.compare(i, 3, L"<A ") == 0) {
            size_t openEnd = text.find(L'>', i + 3);
            if (openEnd != std::wstring::npos) {
                std::wstring aTag = text.substr(i, openEnd - i + 1);
                std::wstring href;
                size_t hPos = aTag.find(L"href=\"");
                if (hPos != std::wstring::npos) {
                    size_t hEnd = aTag.find(L'\"', hPos + 6);
                    if (hEnd != std::wstring::npos) href = aTag.substr(hPos + 6, hEnd - hPos - 6);
                } else {
                    hPos = aTag.find(L"href=\'");
                    if (hPos != std::wstring::npos) {
                        size_t hEnd = aTag.find(L'\'', hPos + 6);
                        if (hEnd != std::wstring::npos) href = aTag.substr(hPos + 6, hEnd - hPos - 6);
                    }
                }
                for (size_t amp = 0; (amp = href.find(L"&amp;", amp)) != std::wstring::npos;) {
                    href.replace(amp, 5, L"&");
                }

                size_t closeTag = text.find(L"</a>", openEnd + 1);
                if (closeTag == std::wstring::npos) closeTag = text.find(L"</A>", openEnd + 1);

                flushRun();
                int linkId = s_linkIdCounter++;
                if (closeTag != std::wstring::npos) {
                    std::wstring innerText = text.substr(openEnd + 1, closeTag - openEnd - 1);
                    auto inner = ParseInlines(innerText, parentBold, parentItalic, parentUnderline, true, href, linkId,
                                              parentSup, parentSub, parentHasCol, parentCol);
                    spans.insert(spans.end(), inner.begin(), inner.end());
                    i = closeTag + 4;
                } else {
                    std::wstring innerText = text.substr(openEnd + 1);
                    auto inner = ParseInlines(innerText, parentBold, parentItalic, parentUnderline, true, href, linkId,
                                              parentSup, parentSub, parentHasCol, parentCol);
                    spans.insert(spans.end(), inner.begin(), inner.end());
                    break;
                }
                continue;
            }
        }

        // HTML Font: <font color="..."> ... </font>
        if (_wcsnicmp(text.c_str() + i, L"<font", 5) == 0 &&
            (i + 5 < n && (text[i + 5] == L'>' || iswspace(text[i + 5])))) {
            size_t tagEnd = text.find(L'>', i + 5);
            if (tagEnd != std::wstring::npos) {
                std::wstring fontTag = text.substr(i, tagEnd - i + 1);
                COLORREF fCol = parentCol;
                bool hasCol = parentHasCol;

                size_t cPos = fontTag.find(L"color=");
                if (cPos == std::wstring::npos) cPos = fontTag.find(L"COLOR=");
                if (cPos != std::wstring::npos) {
                    size_t valStart = cPos + 6;
                    wchar_t quote = 0;
                    if (valStart < fontTag.size() && (fontTag[valStart] == L'\"' || fontTag[valStart] == L'\'')) {
                        quote = fontTag[valStart];
                        valStart++;
                    }
                    size_t valEnd = valStart;
                    if (quote != 0) {
                        valEnd = fontTag.find(quote, valStart);
                        if (valEnd == std::wstring::npos) valEnd = fontTag.size() - 1;
                    } else {
                        while (valEnd < fontTag.size() && !iswspace(fontTag[valEnd]) && fontTag[valEnd] != L'>')
                            valEnd++;
                    }
                    std::wstring colStr = fontTag.substr(valStart, valEnd - valStart);
                    fCol = ParseColorString(colStr, parentCol);
                    hasCol = true;
                }

                size_t closeTag = std::wstring::npos;
                int depth = 1;
                size_t scan = tagEnd + 1;
                while (scan < text.size()) {
                    if (_wcsnicmp(text.c_str() + scan, L"<font", 5) == 0) {
                        depth++;
                        scan += 5;
                    } else if (_wcsnicmp(text.c_str() + scan, L"</font>", 7) == 0) {
                        depth--;
                        if (depth == 0) {
                            closeTag = scan;
                            break;
                        }
                        scan += 7;
                    } else {
                        scan++;
                    }
                }

                flushRun();
                if (closeTag != std::wstring::npos) {
                    std::wstring inner = text.substr(tagEnd + 1, closeTag - tagEnd - 1);
                    auto innerSpans = ParseInlines(inner, parentBold, parentItalic, parentUnderline, parentLink,
                                                   parentUrl, parentLinkId, parentSup, parentSub, hasCol, fCol);
                    spans.insert(spans.end(), innerSpans.begin(), innerSpans.end());
                    i = closeTag + 7;
                } else {
                    std::wstring inner = text.substr(tagEnd + 1);
                    auto innerSpans = ParseInlines(inner, parentBold, parentItalic, parentUnderline, parentLink,
                                                   parentUrl, parentLinkId, parentSup, parentSub, hasCol, fCol);
                    spans.insert(spans.end(), innerSpans.begin(), innerSpans.end());
                    break;
                }
                continue;
            }
        }

        // HTML Span: <span style="..."> ... </span>
        if (_wcsnicmp(text.c_str() + i, L"<span", 5) == 0 &&
            (i + 5 < n && (text[i + 5] == L'>' || iswspace(text[i + 5])))) {
            size_t tagEnd = text.find(L'>', i + 5);
            if (tagEnd != std::wstring::npos) {
                std::wstring spanTag = text.substr(i, tagEnd - i + 1);
                COLORREF sCol = parentCol;
                bool hasCol = parentHasCol;
                bool sBold = parentBold;
                bool sItalic = parentItalic;
                bool sUnderline = parentUnderline;

                size_t stPos = spanTag.find(L"style=");
                if (stPos == std::wstring::npos) stPos = spanTag.find(L"STYLE=");
                if (stPos != std::wstring::npos) {
                    size_t valStart = stPos + 6;
                    wchar_t quote = 0;
                    if (valStart < spanTag.size() && (spanTag[valStart] == L'\"' || spanTag[valStart] == L'\'')) {
                        quote = spanTag[valStart];
                        valStart++;
                    }
                    size_t valEnd = valStart;
                    if (quote != 0) {
                        valEnd = spanTag.find(quote, valStart);
                        if (valEnd == std::wstring::npos) valEnd = spanTag.size() - 1;
                    } else {
                        while (valEnd < spanTag.size() && spanTag[valEnd] != L'>')
                            valEnd++;
                    }
                    std::wstring styleStr = spanTag.substr(valStart, valEnd - valStart);

                    size_t colPos = styleStr.find(L"color:");
                    if (colPos == std::wstring::npos) colPos = styleStr.find(L"COLOR:");
                    if (colPos != std::wstring::npos) {
                        size_t cValStart = colPos + 6;
                        while (cValStart < styleStr.size() && iswspace(styleStr[cValStart]))
                            cValStart++;
                        size_t cValEnd = styleStr.find(L';', cValStart);
                        if (cValEnd == std::wstring::npos) cValEnd = styleStr.size();
                        std::wstring colStr = styleStr.substr(cValStart, cValEnd - cValStart);
                        sCol = ParseColorString(colStr, parentCol);
                        hasCol = true;
                    }
                    if (styleStr.find(L"font-weight: bold") != std::wstring::npos ||
                        styleStr.find(L"font-weight:bold") != std::wstring::npos ||
                        styleStr.find(L"font-weight: 700") != std::wstring::npos ||
                        styleStr.find(L"font-weight:700") != std::wstring::npos) {
                        sBold = true;
                    }
                    if (styleStr.find(L"font-style: italic") != std::wstring::npos ||
                        styleStr.find(L"font-style:italic") != std::wstring::npos) {
                        sItalic = true;
                    }
                    if (styleStr.find(L"text-decoration: underline") != std::wstring::npos ||
                        styleStr.find(L"text-decoration:underline") != std::wstring::npos) {
                        sUnderline = true;
                    }
                }

                size_t closeTag = std::wstring::npos;
                int depth = 1;
                size_t scan = tagEnd + 1;
                while (scan < text.size()) {
                    if (_wcsnicmp(text.c_str() + scan, L"<span", 5) == 0) {
                        depth++;
                        scan += 5;
                    } else if (_wcsnicmp(text.c_str() + scan, L"</span>", 7) == 0) {
                        depth--;
                        if (depth == 0) {
                            closeTag = scan;
                            break;
                        }
                        scan += 7;
                    } else {
                        scan++;
                    }
                }

                flushRun();
                if (closeTag != std::wstring::npos) {
                    std::wstring inner = text.substr(tagEnd + 1, closeTag - tagEnd - 1);
                    auto innerSpans = ParseInlines(inner, sBold, sItalic, sUnderline, parentLink, parentUrl,
                                                   parentLinkId, parentSup, parentSub, hasCol, sCol);
                    spans.insert(spans.end(), innerSpans.begin(), innerSpans.end());
                    i = closeTag + 7;
                } else {
                    std::wstring inner = text.substr(tagEnd + 1);
                    auto innerSpans = ParseInlines(inner, sBold, sItalic, sUnderline, parentLink, parentUrl,
                                                   parentLinkId, parentSup, parentSub, hasCol, sCol);
                    spans.insert(spans.end(), innerSpans.begin(), innerSpans.end());
                    break;
                }
                continue;
            }
        }

        // Inline Code: `code` or `` `code` ``
        if (text[i] == L'`') {
            size_t tickLen = 0;
            while (i + tickLen < n && text[i + tickLen] == L'`')
                tickLen++;
            size_t scan = i + tickLen;
            size_t closeTick = std::wstring::npos;
            while (scan < n) {
                if (text[scan] == L'`') {
                    size_t run = 0;
                    while (scan + run < n && text[scan + run] == L'`')
                        run++;
                    if (run == tickLen) {
                        closeTick = scan;
                        break;
                    }
                    scan += run;
                } else {
                    scan++;
                }
            }
            if (closeTick != std::wstring::npos) {
                flushRun();
                InlineSpan sp;
                sp.isCode = true;
                std::wstring codeTxt = text.substr(i + tickLen, closeTick - (i + tickLen));
                if (codeTxt.size() >= 2 && codeTxt.front() == L' ' && codeTxt.back() == L' ' &&
                    codeTxt.find_first_not_of(L' ') != std::wstring::npos) {
                    codeTxt = codeTxt.substr(1, codeTxt.size() - 2);
                }
                sp.text = std::move(codeTxt);
                spans.push_back(sp);
                i = closeTick + tickLen;
                continue;
            }
        }

        // Inline Math: \( ... \)
        if (text.compare(i, 2, L"\\(") == 0) {
            size_t closePos = text.find(L"\\)", i + 2);
            if (closePos != std::wstring::npos && closePos > i + 2) {
                flushRun();
                InlineSpan mSp;
                mSp.isMath = true;
                mSp.text = text.substr(i + 2, closePos - i - 2);
                spans.push_back(std::move(mSp));
                i = closePos + 2;
                continue;
            }
        }

        // Inline Math: $ ... $ (with currency guard)
        if (text[i] == L'$' && i + 1 < n && text[i + 1] != L'$' && !iswspace(text[i + 1])) {
            size_t closePos = std::wstring::npos;
            for (size_t k = i + 1; k < n; ++k) {
                if (text[k] == L'\\' && k + 1 < n) {
                    ++k;
                    continue;
                }
                if (text[k] == L'$') {
                    if (k > i + 1 && !iswspace(text[k - 1]) &&
                        (k + 1 >= n || (text[k + 1] != L'$' && !iswdigit(text[k + 1])))) {
                        closePos = k;
                    }
                    break;
                }
            }
            if (closePos != std::wstring::npos) {
                flushRun();
                InlineSpan mSp;
                mSp.isMath = true;
                mSp.text = text.substr(i + 1, closePos - i - 1);
                spans.push_back(std::move(mSp));
                i = closePos + 1;
                continue;
            }
        }

        // Backslash escape: \* \# \[ \] \_ \` \~ \^ \= \\ \| \< \> \$
        if (text[i] == L'\\' && i + 1 < n) {
            wchar_t next = text[i + 1];
            if (next == L'*' || next == L'#' || next == L'[' || next == L']' || next == L'_' || next == L'`' ||
                next == L'~' || next == L'^' || next == L'=' || next == L'\\' || next == L'|' || next == L'<' ||
                next == L'>' || next == L'$') {
                flushRun();
                InlineSpan escSp;
                escSp.text = std::wstring(1, next);
                escSp.bold = parentBold;
                escSp.italic = parentItalic;
                escSp.underline = parentUnderline;
                escSp.strikethrough = parentStrike;
                escSp.isLink = parentLink;
                escSp.linkId = parentLinkId;
                escSp.isSuperscript = parentSup;
                escSp.isSubscript = parentSub;
                spans.push_back(std::move(escSp));
                i += 2;
                continue;
            }
        }

        // Highlight: ==text==
        if (text.compare(i, 2, L"==") == 0) {
            size_t closePos = text.find(L"==", i + 2);
            if (closePos != std::wstring::npos) {
                flushRun();
                auto inner = ParseInlines(text.substr(i + 2, closePos - i - 2), parentBold, parentItalic,
                                          parentUnderline, parentLink, parentUrl, parentLinkId, parentSup, parentSub,
                                          parentHasCol, parentCol, parentStrike);
                for (auto& sp : inner)
                    sp.isMark = true;
                spans.insert(spans.end(), inner.begin(), inner.end());
                i = closePos + 2;
                continue;
            }
        }

        // Strikethrough: ~~text~~
        if (text.compare(i, 2, L"~~") == 0) {
            size_t closePos = text.find(L"~~", i + 2);
            if (closePos != std::wstring::npos) {
                flushRun();
                auto inner = ParseInlines(text.substr(i + 2, closePos - i - 2), parentBold, parentItalic,
                                          parentUnderline, parentLink, parentUrl, parentLinkId, parentSup, parentSub,
                                          parentHasCol, parentCol, true);
                spans.insert(spans.end(), inner.begin(), inner.end());
                i = closePos + 2;
                continue;
            }
        }

        // Bold & Italic: ***text***
        if (text.compare(i, 3, L"***") == 0 || text.compare(i, 3, L"___") == 0) {
            std::wstring marker = text.substr(i, 3);
            size_t closePos = text.find(marker, i + 3);
            if (closePos != std::wstring::npos) {
                flushRun();
                auto inner = ParseInlines(text.substr(i + 3, closePos - i - 3), true, true, parentUnderline, parentLink,
                                          parentUrl, parentLinkId, parentSup, parentSub, parentHasCol, parentCol);
                spans.insert(spans.end(), inner.begin(), inner.end());
                i = closePos + 3;
                continue;
            }
        }

        // Subscript: ~text~ (single tilde, not ~~)
        if (text[i] == L'~' && (i + 1 >= n || text[i + 1] != L'~')) {
            size_t closePos = text.find(L'~', i + 1);
            if (closePos != std::wstring::npos && closePos > i + 1) {
                flushRun();
                auto inner = ParseInlines(text.substr(i + 1, closePos - i - 1), parentBold, parentItalic,
                                          parentUnderline, parentLink, parentUrl, parentLinkId, parentSup, true,
                                          parentHasCol, parentCol, parentStrike);
                spans.insert(spans.end(), inner.begin(), inner.end());
                i = closePos + 1;
                continue;
            }
        }

        // Superscript: ^text^
        if (text[i] == L'^') {
            size_t closePos = text.find(L'^', i + 1);
            if (closePos != std::wstring::npos && closePos > i + 1) {
                flushRun();
                auto inner = ParseInlines(text.substr(i + 1, closePos - i - 1), parentBold, parentItalic,
                                          parentUnderline, parentLink, parentUrl, parentLinkId, true, parentSub,
                                          parentHasCol, parentCol, parentStrike);
                spans.insert(spans.end(), inner.begin(), inner.end());
                i = closePos + 1;
                continue;
            }
        }

        auto isWordChar = [](wchar_t c) -> bool { return iswalnum(c) != 0; };

        // Bold: **text** or __text__
        if (text.compare(i, 2, L"**") == 0 || text.compare(i, 2, L"__") == 0) {
            std::wstring marker = text.substr(i, 2);
            bool isUnderscore = (marker[0] == L'_');
            bool canOpen =
                !isUnderscore || ((i == 0 || !isWordChar(text[i - 1])) && (i + 2 < n && !iswspace(text[i + 2])));
            if (canOpen) {
                size_t searchFrom = i + 2;
                size_t closePos = std::wstring::npos;
                while ((closePos = text.find(marker, searchFrom)) != std::wstring::npos) {
                    bool canClose = !isUnderscore || ((closePos > 0 && !iswspace(text[closePos - 1])) &&
                                                      (closePos + 2 >= n || !isWordChar(text[closePos + 2])));
                    if (canClose) break;
                    searchFrom = closePos + 2;
                }
                if (closePos != std::wstring::npos) {
                    flushRun();
                    auto inner = ParseInlines(text.substr(i + 2, closePos - i - 2), true, parentItalic, parentUnderline,
                                              parentLink, parentUrl, parentLinkId, parentSup, parentSub, parentHasCol,
                                              parentCol, parentStrike);
                    spans.insert(spans.end(), inner.begin(), inner.end());
                    i = closePos + 2;
                    continue;
                }
            }
        }

        // Italic: *text* or _text_
        if (text[i] == L'*' || text[i] == L'_') {
            wchar_t marker = text[i];
            bool isUnderscore = (marker == L'_');
            bool canOpen =
                !isUnderscore || ((i == 0 || !isWordChar(text[i - 1])) && (i + 1 < n && !iswspace(text[i + 1])));
            if (canOpen) {
                size_t searchFrom = i + 1;
                size_t closePos = std::wstring::npos;
                while ((closePos = text.find(marker, searchFrom)) != std::wstring::npos) {
                    bool canClose = !isUnderscore || ((closePos > 0 && !iswspace(text[closePos - 1])) &&
                                                      (closePos + 1 >= n || !isWordChar(text[closePos + 1])));
                    if (canClose) break;
                    searchFrom = closePos + 1;
                }
                if (closePos != std::wstring::npos) {
                    flushRun();
                    auto inner = ParseInlines(text.substr(i + 1, closePos - i - 1), parentBold, true, parentUnderline,
                                              parentLink, parentUrl, parentLinkId, parentSup, parentSub, parentHasCol,
                                              parentCol, parentStrike);
                    spans.insert(spans.end(), inner.begin(), inner.end());
                    i = closePos + 1;
                    continue;
                }
            }
        }

        // HTML Tags: <b>, <strong>, <i>, <em>, <u>, <s>, <sup>, <sub>, <kbd>, <span>
        auto parseHtmlTag = [&](const wchar_t* openT, const wchar_t* closeT, bool b, bool it, bool u, bool sup,
                                bool sub, bool kbd) -> bool {
            size_t openLen = wcslen(openT);
            if (text.compare(i, openLen, openT) == 0) {
                size_t closeLen = wcslen(closeT);
                size_t closePos = text.find(closeT, i + openLen);
                if (closePos != std::wstring::npos) {
                    flushRun();
                    auto inner =
                        ParseInlines(text.substr(i + openLen, closePos - i - openLen), parentBold || b,
                                     parentItalic || it, parentUnderline || u, parentLink, parentUrl, parentLinkId,
                                     parentSup || sup, parentSub || sub, parentHasCol, parentCol);
                    if (kbd)
                        for (auto& sp : inner)
                            sp.isKbd = true;
                    spans.insert(spans.end(), inner.begin(), inner.end());
                    i = closePos + closeLen;
                    return true;
                }
            }
            return false;
        };

        if (parseHtmlTag(L"<b>", L"</b>", true, false, false, false, false, false)) continue;
        if (parseHtmlTag(L"<strong>", L"</strong>", true, false, false, false, false, false)) continue;
        if (parseHtmlTag(L"<i>", L"</i>", false, true, false, false, false, false)) continue;
        if (parseHtmlTag(L"<em>", L"</em>", false, true, false, false, false, false)) continue;
        if (parseHtmlTag(L"<u>", L"</u>", false, false, true, false, false, false)) continue;
        if (parseHtmlTag(L"<ins>", L"</ins>", false, false, true, false, false, false)) continue;
        if (parseHtmlTag(L"<sup>", L"</sup>", false, false, false, true, false, false)) continue;
        if (parseHtmlTag(L"<sub>", L"</sub>", false, false, false, false, true, false)) continue;
        if (parseHtmlTag(L"<kbd>", L"</kbd>", false, false, false, false, false, true)) continue;

        // <del>...</del> or <s>...</s>
        if (text.compare(i, 5, L"<del>") == 0 || text.compare(i, 3, L"<s>") == 0) {
            size_t openLen = (text.compare(i, 5, L"<del>") == 0) ? 5 : 3;
            const wchar_t* closeT = (openLen == 5) ? L"</del>" : L"</s>";
            size_t closePos = text.find(closeT, i + openLen);
            if (closePos != std::wstring::npos) {
                flushRun();
                auto inner = ParseInlines(text.substr(i + openLen, closePos - i - openLen), parentBold, parentItalic,
                                          parentUnderline, parentLink, parentUrl, parentLinkId, parentSup, parentSub,
                                          parentHasCol, parentCol, true);
                spans.insert(spans.end(), inner.begin(), inner.end());
                i = closePos + wcslen(closeT);
                continue;
            }
        }

        // <mark>...</mark>
        if (text.compare(i, 6, L"<mark>") == 0) {
            size_t closePos = text.find(L"</mark>", i + 6);
            if (closePos != std::wstring::npos) {
                flushRun();
                auto inner = ParseInlines(text.substr(i + 6, closePos - i - 6), parentBold, parentItalic,
                                          parentUnderline, parentLink, parentUrl, parentLinkId, parentSup, parentSub,
                                          parentHasCol, parentCol, parentStrike);
                for (auto& sp : inner)
                    sp.isMark = true;
                spans.insert(spans.end(), inner.begin(), inner.end());
                i = closePos + 7;
                continue;
            }
        }

        // <abbr ...>...</abbr>
        if (_wcsnicmp(text.c_str() + i, L"<abbr", 5) == 0 &&
            (i + 5 < n && (text[i + 5] == L'>' || iswspace(text[i + 5])))) {
            size_t tagEnd = text.find(L'>', i + 5);
            if (tagEnd != std::wstring::npos) {
                size_t closePos = text.find(L"</abbr>", tagEnd + 1);
                if (closePos != std::wstring::npos) {
                    std::wstring openTag = text.substr(i, tagEnd - i + 1);
                    std::wstring titleVal;
                    size_t tPos = openTag.find(L"title=\"");
                    if (tPos != std::wstring::npos) {
                        size_t tEnd = openTag.find(L'\"', tPos + 7);
                        if (tEnd != std::wstring::npos) titleVal = openTag.substr(tPos + 7, tEnd - tPos - 7);
                    } else {
                        tPos = openTag.find(L"title='");
                        if (tPos != std::wstring::npos) {
                            size_t tEnd = openTag.find(L'\'', tPos + 7);
                            if (tEnd != std::wstring::npos) titleVal = openTag.substr(tPos + 7, tEnd - tPos - 7);
                        }
                    }
                    flushRun();
                    auto inner = ParseInlines(text.substr(tagEnd + 1, closePos - tagEnd - 1), parentBold, parentItalic,
                                              parentUnderline, parentLink, parentUrl, parentLinkId, parentSup,
                                              parentSub, parentHasCol, parentCol, parentStrike);
                    for (auto& sp : inner) {
                        sp.isAbbr = true;
                        if (!titleVal.empty()) sp.abbrTitle = titleVal;
                    }
                    spans.insert(spans.end(), inner.begin(), inner.end());
                    i = closePos + 7;
                    continue;
                }
            }
        }

        // Bare http:// or https:// autolink
        if (!parentLink && (text.compare(i, 8, L"https://") == 0 || text.compare(i, 7, L"http://") == 0) &&
            (i == 0 || iswspace(text[i - 1]) || text[i - 1] == L'(' || text[i - 1] == L'[' || text[i - 1] == L'<')) {
            size_t uEnd = i;
            while (uEnd < n && !iswspace(text[uEnd]) && text[uEnd] != L'<' && text[uEnd] != L'>' &&
                   text[uEnd] != L'"' && text[uEnd] != L'\'') {
                uEnd++;
            }
            while (uEnd > i && (text[uEnd - 1] == L'.' || text[uEnd - 1] == L',' || text[uEnd - 1] == L';' ||
                                text[uEnd - 1] == L':' || text[uEnd - 1] == L')')) {
                uEnd--;
            }
            if (uEnd > i + 8) {
                flushRun();
                std::wstring url = text.substr(i, uEnd - i);
                InlineSpan sp;
                sp.text = url;
                sp.bold = parentBold;
                sp.italic = parentItalic;
                sp.underline = parentUnderline;
                sp.isLink = true;
                sp.linkUrl = url;
                sp.linkId = s_linkIdCounter++;
                sp.isSuperscript = parentSup;
                sp.isSubscript = parentSub;
                sp.hasCustomColor = parentHasCol;
                sp.customColor = parentCol;
                spans.push_back(std::move(sp));
                i = uEnd;
                continue;
            }
        }

        // Autolinks (<https://...>, <http://...>, <user@domain.tld>) or skip generic HTML wrapper tags
        if (text[i] == L'<') {
            size_t tagEnd = text.find(L'>', i + 1);
            if (tagEnd != std::wstring::npos && tagEnd - i <= 1024) {
                std::wstring tagContent = text.substr(i + 1, tagEnd - i - 1);
                bool hasSpace = (tagContent.find_first_of(L" \t\r\n") != std::wstring::npos);
                bool isUrl = !hasSpace &&
                             (tagContent.compare(0, 8, L"https://") == 0 || tagContent.compare(0, 7, L"http://") == 0);
                size_t atPos = tagContent.find(L'@');
                bool isEmail = !hasSpace && !isUrl && atPos != std::wstring::npos && atPos > 0 &&
                               tagContent.find(L'.', atPos + 1) != std::wstring::npos;
                if (isUrl || isEmail) {
                    flushRun();
                    int linkId = s_linkIdCounter++;
                    InlineSpan sp;
                    sp.text = tagContent;
                    sp.bold = parentBold;
                    sp.italic = parentItalic;
                    sp.underline = parentUnderline;
                    sp.strikethrough = parentStrike;
                    sp.isLink = true;
                    sp.linkUrl = isEmail ? (L"mailto:" + tagContent) : tagContent;
                    sp.linkId = linkId;
                    sp.isSuperscript = parentSup;
                    sp.isSubscript = parentSub;
                    sp.hasCustomColor = parentHasCol;
                    sp.customColor = parentCol;
                    spans.push_back(std::move(sp));
                    i = tagEnd + 1;
                    continue;
                }
                i = tagEnd + 1;
                continue;
            }
        }

        // GitHub Emoji Shortcodes (:smile:, :rocket:, etc.)
        if (text[i] == L':') {
            size_t endColon = text.find(L':', i + 1);
            if (endColon != std::wstring::npos && endColon > i + 1 && endColon - i <= 48) {
                std::wstring candidate = text.substr(i + 1, endColon - i - 1);
                bool validChars = true;
                for (wchar_t ch : candidate) {
                    if (!((ch >= L'a' && ch <= L'z') || (ch >= L'A' && ch <= L'Z') || (ch >= L'0' && ch <= L'9') ||
                          ch == L'_' || ch == L'+' || ch == L'-')) {
                        validChars = false;
                        break;
                    }
                }
                if (validChars) {
                    if (const wchar_t* em = ShellThumbsEmoji::LookupEmoji(candidate)) {
                        curRun += em;
                        i = endColon + 1;
                        continue;
                    }
                }
            }
        }

        curRun += text[i++];
    }

    flushRun();
    return spans;
}
