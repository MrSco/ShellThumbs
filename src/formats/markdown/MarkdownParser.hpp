// SPDX-License-Identifier: MIT
// MarkdownParser.hpp: Umbrella Markdown parser combining media, inline, table/list, and block parsers.
#pragma once

#include "parsers/TableAndListHelpers.hpp"

static std::vector<BlockNode> ParseMarkdownLines(const std::vector<std::wstring>& lines, size_t& i, int& detailsCounter,
                                                 int& codeCounter, int baseIndent = 0) {
    std::vector<BlockNode> blocks;
    std::wstring pendingLinkHref;
    size_t n = lines.size();

    while (i < n) {
        const std::wstring& raw = lines[i];

        if (raw.find_first_not_of(L" \t") == std::wstring::npos) {
            i++;
            continue;
        }

        size_t firstChar = raw.find_first_not_of(L" \t");
        std::wstring trimmed = raw.substr(firstChar);
        size_t lastChar = trimmed.find_last_not_of(L" \t\r\n");
        if (lastChar != std::wstring::npos) {
            trimmed = trimmed.substr(0, lastChar + 1);
        }

        // Frontmatter (YAML --- or TOML +++) at document start
        if (i == 0 && (trimmed == L"---" || trimmed == L"+++")) {
            std::wstring marker = trimmed;
            size_t endFm = std::wstring::npos;
            for (size_t f = 1; f < n && f < 100; ++f) {
                size_t cf = lines[f].find_first_not_of(L" \t");
                if (cf != std::wstring::npos) {
                    std::wstring ctrim = lines[f].substr(cf);
                    size_t cEnd = ctrim.find_last_not_of(L" \t\r\n");
                    if (cEnd != std::wstring::npos) ctrim = ctrim.substr(0, cEnd + 1);
                    if (ctrim == marker) {
                        endFm = f;
                        break;
                    }
                }
            }
            if (endFm != std::wstring::npos) {
                BlockNode fmTable;
                fmTable.type = BlockType::Table;
                fmTable.table.colAlignments = {Align::Left, Align::Left};
                for (size_t f = 1; f < endFm; ++f) {
                    size_t cf = lines[f].find_first_not_of(L" \t");
                    if (cf == std::wstring::npos) continue;
                    std::wstring fline = lines[f].substr(cf);
                    size_t colon = fline.find(L':');
                    if (colon != std::wstring::npos) {
                        std::wstring k = fline.substr(0, colon);
                        std::wstring v = fline.substr(colon + 1);
                        size_t vs = v.find_first_not_of(L" \t");
                        v = (vs != std::wstring::npos) ? v.substr(vs) : L"";
                        fmTable.table.rows.push_back({{ParseInlines(k)}, {ParseInlines(v)}});
                    }
                }
                if (!fmTable.table.rows.empty()) {
                    blocks.push_back(std::move(fmTable));
                }
                i = endFm + 1;
                continue;
            }
        }

        // Skip Markdown Link Reference Definitions: [id]: http://...
        if (trimmed.front() == L'[' && trimmed.find(L"]: ") != std::wstring::npos) {
            i++;
            continue;
        }

        // Skip Container Directives: :::
        if (trimmed.compare(0, 3, L":::") == 0) {
            i++;
            continue;
        }

        // Standalone HTML comments <!-- ... -->
        if (trimmed.compare(0, 4, L"<!--") == 0) {
            while (i < n) {
                if (lines[i].find(L"-->") != std::wstring::npos) {
                    i++;
                    break;
                }
                i++;
            }
            continue;
        }

        // Embedded Scripts & Styles - skip completely
        if (_wcsnicmp(trimmed.c_str(), L"<script", 7) == 0 || _wcsnicmp(trimmed.c_str(), L"<style", 6) == 0) {
            std::wstring closeTag = (_wcsnicmp(trimmed.c_str(), L"<script", 7) == 0) ? L"</script>" : L"</style>";
            while (i < n) {
                std::wstring upper = lines[i];
                for (auto& ch : upper)
                    ch = towlower(ch);
                std::wstring closeLower = closeTag;
                for (auto& ch : closeLower)
                    ch = towlower(ch);
                if (upper.find(closeLower) != std::wstring::npos) {
                    i++;
                    break;
                }
                i++;
            }
            continue;
        }

        // HTML <video ...>...</video> block
        if (_wcsnicmp(trimmed.c_str(), L"<video", 6) == 0) {
            std::wstring videoHtml = trimmed;
            if (videoHtml.find(L"/>") == std::wstring::npos && videoHtml.find(L"</video>") == std::wstring::npos &&
                videoHtml.find(L"</VIDEO>") == std::wstring::npos) {
                size_t j = i + 1;
                while (j < n) {
                    videoHtml += L" " + lines[j];
                    if (lines[j].find(L"</video>") != std::wstring::npos ||
                        lines[j].find(L"</VIDEO>") != std::wstring::npos) {
                        j++;
                        break;
                    }
                    j++;
                }
                i = j;
            } else {
                i++;
            }

            auto extractAttr = [&](const std::wstring& attrName) -> std::wstring {
                std::wstring lowerHtml = videoHtml;
                for (auto& ch : lowerHtml)
                    ch = (wchar_t)towlower(ch);
                std::wstring key = attrName + L"=";
                size_t pos = lowerHtml.find(key);
                if (pos == std::wstring::npos) return L"";
                pos += key.size();
                while (pos < videoHtml.size() && (videoHtml[pos] == L' ' || videoHtml[pos] == L'\t'))
                    pos++;
                if (pos >= videoHtml.size()) return L"";
                wchar_t quote = videoHtml[pos];
                if (quote == L'"' || quote == L'\'') {
                    size_t end = videoHtml.find(quote, pos + 1);
                    if (end != std::wstring::npos) return videoHtml.substr(pos + 1, end - pos - 1);
                } else {
                    size_t end = videoHtml.find_first_of(L" \t>", pos);
                    if (end != std::wstring::npos) return videoHtml.substr(pos, end - pos);
                }
                return L"";
            };

            std::wstring src = extractAttr(L"src");
            std::wstring wStr = extractAttr(L"width");
            std::wstring hStr = extractAttr(L"height");
            if (!src.empty()) {
                BlockNode vNode;
                vNode.type = BlockType::Video;
                vNode.videoSrc = src;
                vNode.videoReqW = wStr.empty() ? 0 : _wtoi(wStr.c_str());
                vNode.videoReqH = hStr.empty() ? 0 : _wtoi(hStr.c_str());
                blocks.push_back(std::move(vNode));
            }
            continue;
        }

        // Standalone <a href="..."> wrapper or </a> closing tag
        if (_wcsnicmp(trimmed.c_str(), L"<a ", 3) == 0 && trimmed.find(L"</a>") == std::wstring::npos &&
            trimmed.find(L"</A>") == std::wstring::npos && trimmed.back() == L'>') {
            size_t hPos = trimmed.find(L"href=\"");
            wchar_t q = L'\"';
            if (hPos == std::wstring::npos) {
                hPos = trimmed.find(L"href='");
                q = L'\'';
            }
            if (hPos != std::wstring::npos) {
                size_t hEnd = trimmed.find(q, hPos + 6);
                if (hEnd != std::wstring::npos) {
                    pendingLinkHref = trimmed.substr(hPos + 6, hEnd - hPos - 6);
                    for (size_t amp = 0; (amp = pendingLinkHref.find(L"&amp;", amp)) != std::wstring::npos;) {
                        pendingLinkHref.replace(amp, 5, L"&");
                    }
                }
            }
            i++;
            continue;
        }
        if (_wcsicmp(trimmed.c_str(), L"</a>") == 0) {
            pendingLinkHref.clear();
            i++;
            continue;
        }

        // HTML <picture>...</picture> block with <source media="(prefers-color-scheme: dark)" srcset="...">
        if (_wcsnicmp(trimmed.c_str(), L"<picture", 8) == 0) {
            std::wstring picHtml = trimmed;
            if (picHtml.find(L"</picture>") == std::wstring::npos &&
                picHtml.find(L"</PICTURE>") == std::wstring::npos) {
                size_t j = i + 1;
                while (j < n) {
                    picHtml += L" " + lines[j];
                    if (lines[j].find(L"</picture>") != std::wstring::npos ||
                        lines[j].find(L"</PICTURE>") != std::wstring::npos) {
                        j++;
                        break;
                    }
                    j++;
                }
                i = j;
            } else {
                i++;
            }

            auto decodeAmp = [](std::wstring s) -> std::wstring {
                for (size_t amp = 0; (amp = s.find(L"&amp;", amp)) != std::wstring::npos;) {
                    s.replace(amp, 5, L"&");
                }
                return s;
            };
            auto extractTagAttr = [&](const std::wstring& tag, const std::wstring& attrName) -> std::wstring {
                std::wstring lowerTag = tag;
                for (auto& ch : lowerTag)
                    ch = (wchar_t)towlower(ch);
                std::wstring key = attrName + L"=";
                size_t pos = lowerTag.find(key);
                if (pos == std::wstring::npos) return L"";
                pos += key.size();
                while (pos < tag.size() && (tag[pos] == L' ' || tag[pos] == L'\t'))
                    pos++;
                if (pos >= tag.size()) return L"";
                wchar_t quote = tag[pos];
                if (quote == L'"' || quote == L'\'') {
                    size_t end = tag.find(quote, pos + 1);
                    if (end != std::wstring::npos) return tag.substr(pos + 1, end - pos - 1);
                } else {
                    size_t end = tag.find_first_of(L" \t>", pos);
                    if (end != std::wstring::npos) return tag.substr(pos, end - pos);
                }
                return L"";
            };

            std::wstring lightSrc, darkSrc, altText;
            int imgW = 0, imgH = 0;
            size_t scan = 0;
            while (scan < picHtml.size()) {
                size_t lt = picHtml.find(L'<', scan);
                if (lt == std::wstring::npos) break;
                size_t gt = picHtml.find(L'>', lt + 1);
                if (gt == std::wstring::npos) break;
                std::wstring tag = picHtml.substr(lt, gt - lt + 1);
                if (_wcsnicmp(tag.c_str(), L"<source", 7) == 0) {
                    std::wstring media = extractTagAttr(tag, L"media");
                    std::wstring srcset = decodeAmp(extractTagAttr(tag, L"srcset"));
                    size_t sp = srcset.find_first_of(L" \t,");
                    if (sp != std::wstring::npos) srcset = srcset.substr(0, sp);
                    if (!srcset.empty()) {
                        for (auto& ch : media)
                            ch = (wchar_t)towlower(ch);
                        if (media.find(L"prefers-color-scheme: dark") != std::wstring::npos ||
                            media.find(L"prefers-color-scheme:dark") != std::wstring::npos) {
                            darkSrc = srcset;
                        } else if (media.find(L"prefers-color-scheme: light") != std::wstring::npos ||
                                   media.find(L"prefers-color-scheme:light") != std::wstring::npos) {
                            lightSrc = srcset;
                        }
                    }
                } else if (_wcsnicmp(tag.c_str(), L"<img", 4) == 0) {
                    std::wstring src = decodeAmp(extractTagAttr(tag, L"src"));
                    if (lightSrc.empty() && !src.empty()) lightSrc = src;
                    altText = extractTagAttr(tag, L"alt");
                    std::wstring wS = extractTagAttr(tag, L"width");
                    std::wstring hS = extractTagAttr(tag, L"height");
                    if (!wS.empty()) imgW = _wtoi(wS.c_str());
                    if (!hS.empty()) imgH = _wtoi(hS.c_str());
                }
                scan = gt + 1;
            }

            if (!lightSrc.empty() || !darkSrc.empty()) {
                if (lightSrc.empty()) lightSrc = darkSrc;
                BlockNode pNode;
                pNode.type = BlockType::Paragraph;
                InlineSpan sp;
                sp.isImage = true;
                sp.imageUrl = lightSrc;
                sp.imageUrlDark = darkSrc;
                sp.text = altText;
                sp.customW = imgW;
                sp.customH = imgH;
                sp.isInlineImage = false;
                if (!pendingLinkHref.empty()) {
                    static int s_picLinkId = 100000;
                    sp.isLink = true;
                    sp.linkUrl = pendingLinkHref;
                    sp.linkId = s_picLinkId++;
                }
                pNode.inlines.push_back(std::move(sp));
                blocks.push_back(std::move(pNode));
            }
            continue;
        }

        // Standalone GitHub user-attachment media URL -> inline video block
        if (_wcsnicmp(trimmed.c_str(), L"https://github.com/user-attachments/assets/", 43) == 0 &&
            trimmed.find_first_of(L" \t") == std::wstring::npos) {
            BlockNode vNode;
            vNode.type = BlockType::Video;
            vNode.videoSrc = trimmed;
            blocks.push_back(std::move(vNode));
            i++;
            continue;
        }

        // Standalone HTML block wrapper tags without text
        if (trimmed.front() == L'<' && trimmed.back() == L'>' && trimmed.find(L'>') == trimmed.size() - 1) {
            if (_wcsicmp(trimmed.c_str(), L"<hr>") == 0 || _wcsicmp(trimmed.c_str(), L"<hr/>") == 0 ||
                _wcsicmp(trimmed.c_str(), L"<hr />") == 0) {
                BlockNode hrNode;
                hrNode.type = BlockType::ThematicBreak;
                blocks.push_back(hrNode);
                i++;
                continue;
            }

            if (trimmed.compare(0, 8, L"<details") != 0 && trimmed.compare(0, 8, L"<DETAILS") != 0 &&
                trimmed.compare(0, 10, L"</details>") != 0 && trimmed.compare(0, 10, L"</DETAILS>") != 0 &&
                !(trimmed.size() >= 4 && (trimmed[1] == L'h' || trimmed[1] == L'H') && trimmed[2] >= L'1' &&
                  trimmed[2] <= L'6') &&
                trimmed.compare(0, 2, L"<p") != 0 && trimmed.compare(0, 2, L"<P") != 0 &&
                trimmed.compare(0, 4, L"<img") != 0 && trimmed.compare(0, 4, L"<IMG") != 0) {
                i++;
                continue;
            }
        }

        // Check details closing
        if (trimmed.compare(0, 10, L"</details>") == 0 || trimmed.compare(0, 10, L"</DETAILS>") == 0) {
            i++;
            break;
        }

        // Details Collapsible Block: <details ...>
        if (trimmed.compare(0, 8, L"<details") == 0 || trimmed.compare(0, 8, L"<DETAILS") == 0) {
            BlockNode dNode;
            dNode.type = BlockType::Details;
            dNode.detailsId = detailsCounter++;
            dNode.indentLevel = baseIndent;
            dNode.isOpen = (trimmed.find(L"open") != std::wstring::npos || trimmed.find(L"OPEN") != std::wstring::npos);

            i++;
            // Check if summary is on next lines
            while (i < n) {
                size_t sf = lines[i].find_first_not_of(L" \t");
                if (sf == std::wstring::npos) {
                    i++;
                    continue;
                }
                std::wstring sLine = lines[i].substr(sf);

                if (sLine.compare(0, 8, L"<summary") == 0 || sLine.compare(0, 8, L"<SUMMARY") == 0) {
                    size_t sEnd = sLine.find(L'>', 8);
                    if (sEnd != std::wstring::npos) {
                        size_t sClose = sLine.find(L"</summary>", sEnd + 1);
                        if (sClose == std::wstring::npos) sClose = sLine.find(L"</SUMMARY>", sEnd + 1);
                        std::wstring sumText = (sClose != std::wstring::npos)
                                                   ? sLine.substr(sEnd + 1, sClose - sEnd - 1)
                                                   : sLine.substr(sEnd + 1);
                        dNode.summaryInlines = ParseInlines(sumText);
                        for (auto& sp : dNode.summaryInlines)
                            sp.bold = true;
                    }
                    i++;
                    break;
                }
                break;
            }

            // Parse child blocks until </details>
            dNode.childBlocks = ParseMarkdownLines(lines, i, detailsCounter, codeCounter, baseIndent + 1);
            blocks.push_back(dNode);
            continue;
        }

        // Fenced Code Block (``` or ~~~, 3+ chars)
        if (trimmed.compare(0, 3, L"```") == 0 || trimmed.compare(0, 3, L"~~~") == 0) {
            wchar_t markerChar = trimmed[0];
            size_t openLen = 0;
            while (openLen < trimmed.size() && trimmed[openLen] == markerChar)
                openLen++;
            std::wstring lang = trimmed.substr(openLen);
            size_t lf = lang.find_first_not_of(L" \t");
            lang = (lf != std::wstring::npos) ? lang.substr(lf) : L"";

            BlockNode node;
            node.type = BlockType::CodeBlock;
            node.codeLang = lang;
            node.codeBlockId = codeCounter++;
            i++;
            while (i < n) {
                size_t c = lines[i].find_first_not_of(L" \t");
                if (c != std::wstring::npos) {
                    size_t closeLen = 0;
                    while (c + closeLen < lines[i].size() && lines[i][c + closeLen] == markerChar)
                        closeLen++;
                    if (closeLen >= openLen &&
                        lines[i].find_first_not_of(L" \t\r\n", c + closeLen) == std::wstring::npos) {
                        i++;
                        break;
                    }
                }
                node.codeLines.push_back(lines[i]);
                i++;
            }
            // Route math/latex/katex fenced blocks to MathBlock and mermaid fenced blocks to Mermaid
            {
                std::wstring langKey;
                for (wchar_t ch : lang) {
                    if (iswspace(ch) || ch == L'{' || ch == L',') break;
                    langKey += (wchar_t)towlower(ch);
                }
                if (langKey == L"math" || langKey == L"latex" || langKey == L"katex") {
                    node.type = BlockType::MathBlock;
                    for (size_t k = 0; k < node.codeLines.size(); ++k) {
                        if (k > 0) node.mathSource += L"\n";
                        node.mathSource += node.codeLines[k];
                    }
                }
            }
            blocks.push_back(node);
            continue;
        }

        // Display Math Block: $$ ... $$ or \[ ... \]
        if (trimmed.compare(0, 2, L"$$") == 0 || trimmed.compare(0, 2, L"\\[") == 0) {
            const wchar_t* closeTag = (trimmed[0] == L'$') ? L"$$" : L"\\]";
            BlockNode node;
            node.type = BlockType::MathBlock;
            std::wstring afterOpen = trimmed.substr(2);
            size_t sameLineClose = afterOpen.rfind(closeTag);
            if (sameLineClose != std::wstring::npos) {
                node.mathSource = afterOpen.substr(0, sameLineClose);
                i++;
            } else {
                std::wstring accum = afterOpen;
                i++;
                while (i < n) {
                    size_t cf = lines[i].find_first_not_of(L" \t");
                    std::wstring ct = (cf != std::wstring::npos) ? lines[i].substr(cf) : L"";
                    size_t ce = ct.find_last_not_of(L" \t\r\n");
                    if (ce != std::wstring::npos) ct = ct.substr(0, ce + 1);
                    size_t cPos = ct.rfind(closeTag);
                    if (cPos != std::wstring::npos && cPos + 2 == ct.size()) {
                        std::wstring tail = ct.substr(0, cPos);
                        if (!tail.empty()) {
                            if (!accum.empty()) accum += L"\n";
                            accum += tail;
                        }
                        i++;
                        break;
                    }
                    if (!accum.empty()) accum += L"\n";
                    accum += lines[i];
                    i++;
                }
                node.mathSource = std::move(accum);
            }
            blocks.push_back(std::move(node));
            continue;
        }

        // Thematic Break
        if (IsHorizontalRule(trimmed)) {
            BlockNode node;
            node.type = BlockType::ThematicBreak;
            blocks.push_back(node);
            i++;
            continue;
        }

        // HTML Heading: <h1 ...>...</h1> through <h6 ...>
        if (trimmed.size() >= 4 && trimmed[0] == L'<' && (trimmed[1] == L'h' || trimmed[1] == L'H') &&
            trimmed[2] >= L'1' && trimmed[2] <= L'6') {
            int level = trimmed[2] - L'0';
            size_t tagEnd = trimmed.find(L'>', 2);
            if (tagEnd != std::wstring::npos) {
                std::wstring closeTag = L"</h" + std::to_wstring(level) + L">";
                std::wstring closeTagUpper = L"</H" + std::to_wstring(level) + L">";
                size_t closePos = trimmed.find(closeTag);
                if (closePos == std::wstring::npos) closePos = trimmed.find(closeTagUpper);

                std::wstring headingText = (closePos != std::wstring::npos)
                                               ? trimmed.substr(tagEnd + 1, closePos - tagEnd - 1)
                                               : trimmed.substr(tagEnd + 1);

                Align hAlign = Align::Left;
                if (trimmed.find(L"align=\"center\"") != std::wstring::npos ||
                    trimmed.find(L"align='center'") != std::wstring::npos)
                    hAlign = Align::Center;
                else if (trimmed.find(L"align=\"right\"") != std::wstring::npos ||
                         trimmed.find(L"align='right'") != std::wstring::npos)
                    hAlign = Align::Right;

                BlockNode node;
                node.type = BlockType::Heading;
                node.headingLevel = level;
                node.alignment = hAlign;
                node.inlines = ParseInlines(headingText);
                blocks.push_back(node);
                i++;
                continue;
            }
        }

        // ATX Heading: # .. ######
        if (trimmed[0] == L'#') {
            int level = 0;
            while (level < (int)trimmed.size() && trimmed[level] == L'#' && level < 6)
                level++;
            if (level < (int)trimmed.size() && iswspace(trimmed[level])) {
                std::wstring headingText = trimmed.substr(level + 1);
                size_t lastNonHash = headingText.find_last_not_of(L" #\t");
                if (lastNonHash != std::wstring::npos) headingText = headingText.substr(0, lastNonHash + 1);

                // Strip embedded <img ... /> tags from heading title
                while (true) {
                    size_t imgStart = headingText.find(L"<img");
                    if (imgStart == std::wstring::npos) imgStart = headingText.find(L"<IMG");
                    if (imgStart == std::wstring::npos) break;
                    size_t imgEnd = headingText.find(L'>', imgStart + 4);
                    if (imgEnd != std::wstring::npos) {
                        std::wstring imgTag = headingText.substr(imgStart, imgEnd - imgStart + 1);
                        std::wstring altText;
                        size_t altPos = imgTag.find(L"alt=\"");
                        if (altPos != std::wstring::npos) {
                            size_t altEnd = imgTag.find(L'\"', altPos + 5);
                            if (altEnd != std::wstring::npos) altText = imgTag.substr(altPos + 5, altEnd - altPos - 5);
                        }
                        std::wstring rep;
                        if (!altText.empty() && altText.find(L"Heart") != std::wstring::npos)
                            rep = L"\x2764\xFE0F ";
                        else if (!altText.empty() && altText.find(L"Star") != std::wstring::npos)
                            rep = L"\x2B50 ";
                        headingText.erase(imgStart, imgEnd - imgStart + 1);
                        if (!rep.empty()) headingText.insert(imgStart, rep);
                    } else
                        break;
                }
                size_t fn = headingText.find_first_not_of(L" \t");
                if (fn != std::wstring::npos) headingText = headingText.substr(fn);

                BlockNode node;
                node.type = BlockType::Heading;
                node.headingLevel = level;
                node.inlines = ParseInlines(headingText);
                blocks.push_back(node);
                i++;
                continue;
            }
        }

        // Blockquote / GitHub Alert: > [!NOTE] ... or > text
        if (trimmed[0] == L'>') {
            BlockNode node;
            node.type = BlockType::Blockquote;
            std::wstring bqText;
            std::vector<std::wstring> innerLines;
            bool firstLine = true;
            while (i < n) {
                size_t bf = lines[i].find_first_not_of(L" \t");
                if (bf == std::wstring::npos || lines[i][bf] != L'>') break;
                std::wstring bqLine = lines[i].substr(bf + 1);
                if (!bqLine.empty() && bqLine[0] == L' ') bqLine.erase(0, 1);
                if (firstLine) {
                    firstLine = false;
                    size_t bqf = bqLine.find_first_not_of(L" \t");
                    std::wstring trimmedBq = (bqf != std::wstring::npos) ? bqLine.substr(bqf) : L"";
                    auto checkAlert = [&](const wchar_t* tag, AlertType at) -> bool {
                        size_t tlen = wcslen(tag);
                        if (_wcsnicmp(trimmedBq.c_str(), tag, tlen) == 0 &&
                            (trimmedBq.size() == tlen || iswspace(trimmedBq[tlen]))) {
                            node.alertType = at;
                            bqLine = trimmedBq.substr(tlen);
                            size_t af = bqLine.find_first_not_of(L" \t");
                            bqLine = (af != std::wstring::npos) ? bqLine.substr(af) : L"";
                            return true;
                        }
                        return false;
                    };
                    if (!checkAlert(L"[!NOTE]", AlertType::Note) && !checkAlert(L"[!TIP]", AlertType::Tip) &&
                        !checkAlert(L"[!IMPORTANT]", AlertType::Important) &&
                        !checkAlert(L"[!WARNING]", AlertType::Warning)) {
                        checkAlert(L"[!CAUTION]", AlertType::Caution);
                    }
                }
                innerLines.push_back(bqLine);
                if (!bqLine.empty()) {
                    if (!bqText.empty()) bqText += L" ";
                    bqText += bqLine;
                }
                i++;
            }
            if (node.alertType != AlertType::None) {
                node.inlines = ParseInlines(bqText);
            } else {
                size_t innerIdx = 0;
                node.childBlocks = ParseMarkdownLines(innerLines, innerIdx, detailsCounter, codeCounter, 0);
            }
            blocks.push_back(node);
            continue;
        }

        // Markdown Table: | Col1 | Col2 |
        if (trimmed[0] == L'|' && i + 1 < n && IsTableDelimiterLine(lines[i + 1])) {
            BlockNode node;
            node.type = BlockType::Table;

            std::vector<std::wstring> hCells = SplitTableCells(trimmed);
            std::vector<std::wstring> dCells = SplitTableCells(lines[i + 1]);

            for (size_t c = 0; c < dCells.size(); ++c) {
                std::wstring delim = dCells[c];
                size_t dStart = delim.find_first_not_of(L" \t");
                size_t dEnd = delim.find_last_not_of(L" \t");
                if (dStart != std::wstring::npos && dEnd != std::wstring::npos)
                    delim = delim.substr(dStart, dEnd - dStart + 1);
                bool leftColon = (delim.front() == L':');
                bool rightColon = (delim.back() == L':');
                if (leftColon && rightColon)
                    node.table.colAlignments.push_back(Align::Center);
                else if (rightColon)
                    node.table.colAlignments.push_back(Align::Right);
                else
                    node.table.colAlignments.push_back(Align::Left);
            }

            for (size_t c = 0; c < hCells.size(); ++c) {
                TableCell cell;
                cell.align = (c < node.table.colAlignments.size()) ? node.table.colAlignments[c] : Align::Left;
                cell.inlines = ParseInlines(hCells[c]);
                for (auto& sp : cell.inlines)
                    sp.bold = true;
                node.table.headerRow.push_back(cell);
            }

            i += 2;
            while (i < n) {
                size_t rf = lines[i].find_first_not_of(L" \t");
                if (rf == std::wstring::npos || lines[i][rf] != L'|') break;
                std::vector<std::wstring> rCells = SplitTableCells(lines[i].substr(rf));
                std::vector<TableCell> row;
                for (size_t c = 0; c < rCells.size(); ++c) {
                    TableCell cell;
                    cell.align = (c < node.table.colAlignments.size()) ? node.table.colAlignments[c] : Align::Left;
                    cell.inlines = ParseInlines(rCells[c]);
                    row.push_back(cell);
                }
                node.table.rows.push_back(row);
                i++;
            }
            blocks.push_back(node);
            continue;
        }

        // Lists: - , * , + or 1.
        bool isBullet = (trimmed.compare(0, 2, L"- ") == 0 || trimmed.compare(0, 2, L"* ") == 0 ||
                         trimmed.compare(0, 2, L"+ ") == 0);
        bool isNumber = false;
        int numVal = 0;
        size_t numLen = 0;
        if (!isBullet) {
            isNumber = IsNumberedListLine(trimmed, &numLen, &numVal);
        }

        // HTML <li> tag (with content)
        bool isHtmlLi = ((trimmed.compare(0, 3, L"<li") == 0 || trimmed.compare(0, 3, L"<LI") == 0) &&
                         trimmed.size() > 3 && (trimmed[3] == L'>' || iswspace(trimmed[3])));

        if (isBullet || isNumber || isHtmlLi) {
            BlockNode node;
            node.type = BlockType::List;

            while (i < n) {
                size_t lf = lines[i].find_first_not_of(L" \t");
                if (lf == std::wstring::npos) {
                    // Check for indented continuation blocks belonging to the previous list item
                    size_t peek = i + 1;
                    while (peek < n && lines[peek].find_first_not_of(L" \t") == std::wstring::npos)
                        peek++;
                    if (peek < n && !node.listItems.empty()) {
                        size_t pf = lines[peek].find_first_not_of(L" \t");
                        std::wstring ptrim = lines[peek].substr(pf);
                        bool pBullet = (ptrim.compare(0, 2, L"- ") == 0 || ptrim.compare(0, 2, L"* ") == 0 ||
                                        ptrim.compare(0, 2, L"+ ") == 0);
                        bool pNum = !pBullet && IsNumberedListLine(ptrim);
                        if (pf >= 2 && !pBullet && !pNum) {
                            std::vector<std::wstring> contLines;
                            size_t stripCols = (std::min)(pf, (size_t)4);
                            while (peek < n) {
                                size_t cf = lines[peek].find_first_not_of(L" \t");
                                if (cf == std::wstring::npos) {
                                    contLines.push_back(L"");
                                    peek++;
                                    continue;
                                }
                                if (cf < 2) break;
                                std::wstring ctrim = lines[peek].substr(cf);
                                bool cBullet = (ctrim.compare(0, 2, L"- ") == 0 || ctrim.compare(0, 2, L"* ") == 0 ||
                                                ctrim.compare(0, 2, L"+ ") == 0);
                                bool cNum = !cBullet && IsNumberedListLine(ctrim);
                                if (cf < stripCols && (cBullet || cNum)) break;
                                contLines.push_back(lines[peek].substr((std::min)(stripCols, cf)));
                                peek++;
                            }
                            if (!contLines.empty()) {
                                size_t ci = 0;
                                auto parsed = ParseMarkdownLines(contLines, ci, detailsCounter, codeCounter, 0);
                                auto& dst = node.listItems.back().childBlocks;
                                dst.insert(dst.end(), parsed.begin(), parsed.end());
                                i = peek;
                                continue;
                            }
                        } else if (pBullet || pNum) {
                            i = peek;
                            continue;
                        }
                    }
                    break;
                }
                std::wstring curLine = lines[i].substr(lf);

                bool curBullet = (curLine.compare(0, 2, L"- ") == 0 || curLine.compare(0, 2, L"* ") == 0 ||
                                  curLine.compare(0, 2, L"+ ") == 0);
                bool curNum = false;
                int curNumVal = 0;
                size_t curNumLen = 0;
                if (!curBullet) {
                    curNum = IsNumberedListLine(curLine, &curNumLen, &curNumVal);
                }

                bool curHtmlLi = ((curLine.compare(0, 3, L"<li") == 0 || curLine.compare(0, 3, L"<LI") == 0) &&
                                  curLine.size() > 3 && (curLine[3] == L'>' || iswspace(curLine[3])));
                if (!curBullet && !curNum && !curHtmlLi) break;

                if (curHtmlLi) {
                    size_t pos = 0;
                    while (pos < curLine.size()) {
                        size_t openLi = curLine.find(L"<li", pos);
                        if (openLi == std::wstring::npos) openLi = curLine.find(L"<LI", pos);
                        if (openLi == std::wstring::npos) break;
                        size_t tagClose = curLine.find(L'>', openLi);
                        if (tagClose == std::wstring::npos) break;
                        size_t closeLi = curLine.find(L"</li>", tagClose);
                        if (closeLi == std::wstring::npos) closeLi = curLine.find(L"</LI>", tagClose);
                        std::wstring itemText;
                        if (closeLi != std::wstring::npos) {
                            itemText = curLine.substr(tagClose + 1, closeLi - tagClose - 1);
                            pos = closeLi + 5;
                        } else {
                            itemText = curLine.substr(tagClose + 1);
                            pos = curLine.size();
                        }
                        size_t itStart = itemText.find_first_not_of(L" \t");
                        if (itStart != std::wstring::npos) {
                            size_t itEnd = itemText.find_last_not_of(L" \t");
                            itemText = itemText.substr(itStart, itEnd - itStart + 1);
                        } else {
                            itemText.clear();
                        }
                        if (!itemText.empty()) {
                            ListItemData item;
                            item.indentLevel = 0;
                            item.number = 0;
                            item.inlines = ParseInlines(itemText);
                            node.listItems.push_back(item);
                        }
                    }
                    i++;
                    continue;
                }

                ListItemData item;
                item.indentLevel = (std::min)(4, (int)(lf / 2));
                item.number = curNum ? curNumVal : 0;

                std::wstring itemText = curLine.substr(curBullet ? 2 : curNumLen);

                // Check Task List
                if (itemText.compare(0, 4, L"[ ] ") == 0) {
                    item.isTask = true;
                    item.isChecked = false;
                    itemText = itemText.substr(4);
                } else if (itemText.compare(0, 4, L"[x] ") == 0 || itemText.compare(0, 4, L"[X] ") == 0) {
                    item.isTask = true;
                    item.isChecked = true;
                    itemText = itemText.substr(4);
                }

                // Consume continuation lines belonging to this list item
                while (i + 1 < n) {
                    size_t nextLf = lines[i + 1].find_first_not_of(L" \t");
                    if (nextLf == std::wstring::npos) break;
                    std::wstring nextTrim = lines[i + 1].substr(nextLf);
                    bool nextBullet = (nextTrim.compare(0, 2, L"- ") == 0 || nextTrim.compare(0, 2, L"* ") == 0 ||
                                       nextTrim.compare(0, 2, L"+ ") == 0);
                    bool nextNum = !nextBullet && IsNumberedListLine(nextTrim);
                    bool nextHtmlLi = ((nextTrim.compare(0, 3, L"<li") == 0 || nextTrim.compare(0, 3, L"<LI") == 0) &&
                                       nextTrim.size() > 3 && (nextTrim[3] == L'>' || iswspace(nextTrim[3])));
                    bool nextHeading = (nextTrim[0] == L'#');
                    bool nextQuote = (nextTrim[0] == L'>');
                    bool nextFence = (nextTrim.compare(0, 3, L"```") == 0 || nextTrim.compare(0, 3, L"~~~") == 0);
                    bool nextHr = (nextTrim.compare(0, 3, L"---") == 0 || nextTrim.compare(0, 3, L"***") == 0 ||
                                   nextTrim.compare(0, 3, L"___") == 0);
                    bool nextTable = (nextTrim[0] == L'|');
                    bool nextBlockHtml =
                        (nextTrim[0] == L'<' &&
                         (_wcsnicmp(nextTrim.c_str(), L"<details", 8) == 0 ||
                          _wcsnicmp(nextTrim.c_str(), L"</details", 9) == 0 ||
                          _wcsnicmp(nextTrim.c_str(), L"<div", 4) == 0 ||
                          _wcsnicmp(nextTrim.c_str(), L"</div", 5) == 0 || _wcsnicmp(nextTrim.c_str(), L"<p", 2) == 0 ||
                          _wcsnicmp(nextTrim.c_str(), L"<table", 6) == 0 ||
                          _wcsnicmp(nextTrim.c_str(), L"<ul", 3) == 0 || _wcsnicmp(nextTrim.c_str(), L"<ol", 3) == 0 ||
                          _wcsnicmp(nextTrim.c_str(), L"<blockquote", 11) == 0 ||
                          _wcsnicmp(nextTrim.c_str(), L"<pre", 4) == 0 || _wcsnicmp(nextTrim.c_str(), L"<hr", 3) == 0));
                    if (nextBullet || nextNum || nextHtmlLi || nextHeading || nextQuote || nextFence || nextHr ||
                        nextTable || nextBlockHtml) {
                        break;
                    }
                    bool hardBreak = (itemText.size() >= 2 && itemText[itemText.size() - 1] == L' ' &&
                                      itemText[itemText.size() - 2] == L' ') ||
                                     (!itemText.empty() && itemText.back() == L'\\');
                    if (hardBreak) {
                        if (!itemText.empty() && itemText.back() == L'\\') itemText.pop_back();
                        itemText += L"\n" + nextTrim;
                    } else {
                        while (!itemText.empty() && (itemText.back() == L' ' || itemText.back() == L'\t')) {
                            itemText.pop_back();
                        }
                        itemText += L" " + nextTrim;
                    }
                    i++;
                }

                item.inlines = ParseInlines(itemText);
                node.listItems.push_back(item);
                i++;
            }
            if (!node.listItems.empty()) {
                blocks.push_back(node);
            }
            continue;
        }

        // HTML Paragraph: <p align="..."> ... </p>
        if (trimmed.compare(0, 2, L"<p") == 0 || trimmed.compare(0, 2, L"<P") == 0) {
            Align pAlign = Align::Left;
            if (trimmed.find(L"align=\"center\"") != std::wstring::npos ||
                trimmed.find(L"align='center'") != std::wstring::npos)
                pAlign = Align::Center;
            else if (trimmed.find(L"align=\"right\"") != std::wstring::npos ||
                     trimmed.find(L"align='right'") != std::wstring::npos)
                pAlign = Align::Right;

            std::wstring pText;
            size_t pOpenEnd = trimmed.find(L'>');
            if (pOpenEnd != std::wstring::npos) pText = trimmed.substr(pOpenEnd + 1);

            size_t pClose = pText.find(L"</p>");
            if (pClose == std::wstring::npos) pClose = pText.find(L"</P>");

            if (pClose != std::wstring::npos) {
                pText = pText.substr(0, pClose);
                i++;
            } else {
                i++;
                while (i < n) {
                    size_t pf = lines[i].find_first_not_of(L" \t");
                    if (pf == std::wstring::npos) {
                        i++;
                        break;
                    }
                    std::wstring pLine = lines[i].substr(pf);
                    if (IsBlockStartLine(pLine)) break;
                    size_t closeP = pLine.find(L"</p>");
                    if (closeP == std::wstring::npos) closeP = pLine.find(L"</P>");
                    if (closeP != std::wstring::npos) {
                        if (!pText.empty()) pText += L" ";
                        pText += pLine.substr(0, closeP);
                        i++;
                        break;
                    }
                    if (!pText.empty()) pText += L" ";
                    pText += pLine;
                    i++;
                }
            }

            BlockNode node;
            node.type = BlockType::Paragraph;
            node.alignment = pAlign;
            node.inlines = ParseInlines(pText);
            if (!node.inlines.empty()) {
                blocks.push_back(node);
            }
            continue;
        }

        // Normal Paragraph
        Align paraAlign = Align::Left;
        // Setext Heading (=== for H1, --- for H2)
        if (i + 1 < n) {
            size_t nf = lines[i + 1].find_first_not_of(L" \t");
            if (nf != std::wstring::npos) {
                std::wstring ntrim = lines[i + 1].substr(nf);
                size_t ne = ntrim.find_last_not_of(L" \t\r\n");
                if (ne != std::wstring::npos) ntrim = ntrim.substr(0, ne + 1);
                bool allEq = !ntrim.empty() && ntrim.find_first_not_of(L'=') == std::wstring::npos;
                bool allDash = !ntrim.empty() && ntrim.find_first_not_of(L'-') == std::wstring::npos;
                if (allEq || allDash) {
                    BlockNode hNode;
                    hNode.type = BlockType::Heading;
                    hNode.headingLevel = allEq ? 1 : 2;
                    hNode.inlines = ParseInlines(trimmed);
                    blocks.push_back(std::move(hNode));
                    i += 2;
                    continue;
                }
            }
        }

        // Indented Code Block (4+ spaces or leading tab)
        if (firstChar >= 4 || raw[0] == L'\t') {
            BlockNode node;
            node.type = BlockType::CodeBlock;
            node.codeBlockId = codeCounter++;
            while (i < n) {
                const std::wstring& cl = lines[i];
                size_t cf = cl.find_first_not_of(L" \t");
                if (cf == std::wstring::npos) {
                    size_t peek = i + 1;
                    while (peek < n && lines[peek].find_first_not_of(L" \t") == std::wstring::npos)
                        peek++;
                    if (peek < n && (lines[peek].find_first_not_of(L" \t") >= 4 || lines[peek][0] == L'\t')) {
                        node.codeLines.push_back(L"");
                        i++;
                        continue;
                    }
                    break;
                }
                if (cf >= 4) {
                    node.codeLines.push_back(cl.substr(4));
                    i++;
                } else if (cl[0] == L'\t') {
                    node.codeLines.push_back(cl.substr(1));
                    i++;
                } else {
                    break;
                }
            }
            blocks.push_back(std::move(node));
            continue;
        }

        // Definition List: Term \n : Definition
        if (i + 1 < n) {
            size_t df = lines[i + 1].find_first_not_of(L" \t");
            if (df != std::wstring::npos && lines[i + 1].compare(df, 2, L": ") == 0) {
                BlockNode termNode;
                termNode.type = BlockType::Paragraph;
                termNode.inlines = ParseInlines(L"**" + trimmed + L"**");
                blocks.push_back(std::move(termNode));
                i++;
                BlockNode defList;
                defList.type = BlockType::List;
                while (i < n) {
                    size_t lf = lines[i].find_first_not_of(L" \t");
                    if (lf == std::wstring::npos || lines[i].compare(lf, 2, L": ") != 0) break;
                    ListItemData item;
                    item.indentLevel = 1;
                    item.inlines = ParseInlines(lines[i].substr(lf + 2));
                    defList.listItems.push_back(std::move(item));
                    i++;
                }
                if (!defList.listItems.empty()) {
                    blocks.push_back(std::move(defList));
                }
                continue;
            }
        }

        std::wstring pText = trimmed;
        i++;
        while (i < n) {
            size_t pf = lines[i].find_first_not_of(L" \t");
            if (pf == std::wstring::npos) break;
            std::wstring pline = lines[i].substr(pf);
            if (IsBlockStartLine(pline)) break;

            pText += L" " + pline;
            i++;
        }

        BlockNode node;
        node.type = BlockType::Paragraph;
        node.alignment = paraAlign;
        node.inlines = ParseInlines(pText);
        if (!node.inlines.empty()) {
            blocks.push_back(node);
        }
    }

    return blocks;
}

static std::vector<BlockNode> ParseMarkdownDocument(const std::wstring& fullText) {
    std::wistringstream stream(fullText);
    std::wstring line;
    std::vector<std::wstring> lines;

    while (std::getline(stream, line)) {
        if (!line.empty() && line.back() == L'\r') line.pop_back();
        lines.push_back(line);
    }

    // Pre-collect Markdown link reference definitions: [id]: url
    GetRefLinkMap().clear();
    for (const auto& l : lines) {
        size_t lf = l.find_first_not_of(L" \t");
        if (lf == std::wstring::npos || l[lf] != L'[') continue;
        size_t sep = l.find(L"]:", lf + 1);
        if (sep == std::wstring::npos) continue;
        std::wstring id = l.substr(lf + 1, sep - lf - 1);
        size_t us = l.find_first_not_of(L" \t", sep + 2);
        if (us == std::wstring::npos) continue;
        size_t ue = l.find_first_of(L" \t\r\n", us);
        std::wstring url = (ue == std::wstring::npos) ? l.substr(us) : l.substr(us, ue - us);
        if (url.size() >= 2 && url.front() == L'<' && url.back() == L'>') {
            url = url.substr(1, url.size() - 2);
        }
        if (!id.empty() && !url.empty()) {
            GetRefLinkMap()[ToLowerAsciiW(id)] = url;
        }
    }

    size_t i = 0;
    int detailsCounter = 1;
    int codeCounter = 1;
    return ParseMarkdownLines(lines, i, detailsCounter, codeCounter, 0);
}

// ─────────────────────────────────────────────────────────────────────────────
// Direct2D & DirectWrite Initialization
// ─────────────────────────────────────────────────────────────────────────────

static void EnsureD2D(MarkdownPreviewData* data) {
    if (!data->d2dFactory) {
        D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, data->d2dFactory.GetAddressOf());
    }
    if (!data->dwriteFactory) {
        DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                            (IUnknown**)data->dwriteFactory.GetAddressOf());
    }
    if (data->d2dFactory && !data->dcTarget) {
        D2D1_RENDER_TARGET_PROPERTIES props =
            D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
                                         D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
                                         0, 0, D2D1_RENDER_TARGET_USAGE_NONE, D2D1_FEATURE_LEVEL_DEFAULT);
        data->d2dFactory->CreateDCRenderTarget(&props, &data->dcTarget);
        data->imageCache.clear();
    }

    DWORD fsOpt = ReadMarkdownRegSetting(L"MarkdownFontSize", 1);
    if (data->fmtBody && data->activeFontSizeOpt != fsOpt) {
        data->fmtH1.Reset();
        data->fmtH2.Reset();
        data->fmtH3.Reset();
        data->fmtH4.Reset();
        data->fmtH5.Reset();
        data->fmtH6.Reset();
        data->fmtBody.Reset();
        data->fmtBodyBold.Reset();
        data->fmtBodyItalic.Reset();
        data->fmtBodyBoldItalic.Reset();
        data->fmtCode.Reset();
        data->fmtSmall.Reset();
        data->layoutDirty = true;
    }

    if (data->dwriteFactory && !data->fmtBody) {
        data->activeFontSizeOpt = fsOpt;
        const wchar_t* fontName = L"Segoe UI";
        const wchar_t* codeFont = L"Cascadia Code";

        float scale = 1.0f;
        if (fsOpt == 0)
            scale = 0.90f; // Small (13px)
        else if (fsOpt == 2)
            scale = 1.18f; // Large (16px)

        data->dwriteFactory->CreateTextFormat(fontName, nullptr, DWRITE_FONT_WEIGHT_BOLD, DWRITE_FONT_STYLE_NORMAL,
                                              DWRITE_FONT_STRETCH_NORMAL, 30.0f * scale, L"en-us", &data->fmtH1);
        data->dwriteFactory->CreateTextFormat(fontName, nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL,
                                              DWRITE_FONT_STRETCH_NORMAL, 23.0f * scale, L"en-us", &data->fmtH2);
        data->dwriteFactory->CreateTextFormat(fontName, nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL,
                                              DWRITE_FONT_STRETCH_NORMAL, 18.5f * scale, L"en-us", &data->fmtH3);
        data->dwriteFactory->CreateTextFormat(fontName, nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL,
                                              DWRITE_FONT_STRETCH_NORMAL, 15.5f * scale, L"en-us", &data->fmtH4);
        data->dwriteFactory->CreateTextFormat(fontName, nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL,
                                              DWRITE_FONT_STRETCH_NORMAL, 14.0f * scale, L"en-us", &data->fmtH5);
        data->dwriteFactory->CreateTextFormat(fontName, nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL,
                                              DWRITE_FONT_STRETCH_NORMAL, 12.5f * scale, L"en-us", &data->fmtH6);

        data->dwriteFactory->CreateTextFormat(fontName, nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                                              DWRITE_FONT_STRETCH_NORMAL, 13.5f * scale, L"en-us", &data->fmtBody);
        data->dwriteFactory->CreateTextFormat(fontName, nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL,
                                              DWRITE_FONT_STRETCH_NORMAL, 13.5f * scale, L"en-us", &data->fmtBodyBold);
        data->dwriteFactory->CreateTextFormat(fontName, nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_ITALIC,
                                              DWRITE_FONT_STRETCH_NORMAL, 13.5f * scale, L"en-us",
                                              &data->fmtBodyItalic);
        data->dwriteFactory->CreateTextFormat(fontName, nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_ITALIC,
                                              DWRITE_FONT_STRETCH_NORMAL, 13.5f * scale, L"en-us",
                                              &data->fmtBodyBoldItalic);

        data->dwriteFactory->CreateTextFormat(codeFont, nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                                              DWRITE_FONT_STRETCH_NORMAL, 12.5f * scale, L"en-us", &data->fmtCode);
        if (data->fmtCode) {
            data->fmtCode->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            data->fmtCode->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        }
        data->dwriteFactory->CreateTextFormat(fontName, nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                                              DWRITE_FONT_STRETCH_NORMAL, 11.0f * scale, L"en-us", &data->fmtSmall);
        if (data->fmtSmall) {
            data->fmtSmall->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            data->fmtSmall->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        }

        HRESULT hr = data->dwriteFactory->CreateTextFormat(L"Segoe Fluent Icons", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                                           DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 12.0f,
                                                           L"en-us", &data->fmtIcon);
        if (FAILED(hr) || !data->fmtIcon) {
            data->dwriteFactory->CreateTextFormat(L"Segoe MDL2 Assets", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                                  DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 12.0f, L"en-us",
                                                  &data->fmtIcon);
        }
        if (data->fmtIcon) {
            data->fmtIcon->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            data->fmtIcon->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            data->fmtIcon->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        }
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// Layout & Flow Engine
// ─────────────────────────────────────────────────────────────────────────────
