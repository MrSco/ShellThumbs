// SPDX-License-Identifier: MIT
// TableAndListHelpers.hpp: Table delimiter, cell splitting, heading slug, and list-item helpers.
#pragma once

#include "../MarkdownTypes.h"
#include "InlineParser.hpp"

static bool IsHorizontalRule(const std::wstring& line) {
    if (line.size() < 3) return false;
    wchar_t ch = line[0];
    if (ch != L'-' && ch != L'*' && ch != L'_') return false;
    int count = 0;
    for (wchar_t c : line) {
        if (c == ch)
            count++;
        else if (c != L' ' && c != L'\t')
            return false;
    }
    return count >= 3;
}

static bool IsTableDelimiterLine(const std::wstring& line) {
    if (line.find(L'|') == std::wstring::npos) return false;
    for (wchar_t ch : line) {
        if (ch != L'|' && ch != L'-' && ch != L':' && ch != L' ' && ch != L'\t') return false;
    }
    return true;
}

static std::vector<std::wstring> SplitTableCells(const std::wstring& line) {
    std::vector<std::wstring> cells;
    std::wstring cur;
    size_t backtickRun = 0;
    for (size_t idx = 0; idx < line.size();) {
        wchar_t ch = line[idx];
        if (ch == L'`') {
            size_t run = 0;
            while (idx + run < line.size() && line[idx + run] == L'`')
                run++;
            if (backtickRun == 0)
                backtickRun = run;
            else if (run == backtickRun)
                backtickRun = 0;
            cur.append(line, idx, run);
            idx += run;
            continue;
        }
        if (ch == L'\\' && idx + 1 < line.size() && line[idx + 1] == L'|') {
            if (backtickRun > 0)
                cur += L'|';
            else
                cur += L"\\|";
            idx += 2;
            continue;
        }
        if (ch == L'|' && backtickRun == 0) {
            cells.push_back(cur);
            cur.clear();
            idx++;
            continue;
        }
        cur += ch;
        idx++;
    }
    cells.push_back(cur);
    if (!cells.empty() && cells.front().find_first_not_of(L" \t") == std::wstring::npos) cells.erase(cells.begin());
    if (!cells.empty() && cells.back().find_first_not_of(L" \t") == std::wstring::npos) cells.pop_back();
    return cells;
}

static std::wstring MakeHeadingSlug(const std::wstring& text) {
    std::wstring slug;
    for (wchar_t ch : text) {
        if (iswalnum(ch) || ch == L'-' || ch == L'_') {
            slug += (wchar_t)towlower(ch);
        } else if (iswspace(ch)) {
            slug += L'-';
        }
    }
    return slug;
}

static bool IsNumberedListLine(const std::wstring& line, size_t* outPrefixLen = nullptr, int* outNumVal = nullptr) {
    size_t dotPos = line.find(L". ");
    if (dotPos == std::wstring::npos) dotPos = line.find(L") ");
    if (dotPos != std::wstring::npos && dotPos > 0 && dotPos <= 9) {
        for (size_t d = 0; d < dotPos; ++d) {
            if (!iswdigit(line[d])) return false;
        }
        if (outPrefixLen) *outPrefixLen = dotPos + 2;
        if (outNumVal) *outNumVal = _wtoi(line.substr(0, dotPos).c_str());
        return true;
    }
    return false;
}

static bool IsBlockStartLine(const std::wstring& line) {
    if (line.empty()) return false;
    if (line.compare(0, 3, L"```") == 0 || line.compare(0, 3, L"~~~") == 0) return true;
    if (line.compare(0, 2, L"$$") == 0 || line.compare(0, 2, L"\\[") == 0) return true;
    if (IsHorizontalRule(line)) return true;
    if (line[0] == L'#' || line[0] == L'>') return true;
    if (line.compare(0, 2, L"- ") == 0 || line.compare(0, 2, L"* ") == 0 || line.compare(0, 2, L"+ ") == 0) return true;
    if (IsNumberedListLine(line)) return true;
    if (line[0] == L'|') return true;
    if (line.compare(0, 4, L"<!--") == 0) return true;
    if (_wcsnicmp(line.c_str(), L"<p", 2) == 0) return true;
    if (_wcsnicmp(line.c_str(), L"<details", 8) == 0 || _wcsnicmp(line.c_str(), L"</details>", 10) == 0) return true;
    if (_wcsnicmp(line.c_str(), L"<video", 6) == 0 || _wcsnicmp(line.c_str(), L"</video>", 8) == 0) return true;
    if (_wcsnicmp(line.c_str(), L"<ul", 3) == 0 || _wcsnicmp(line.c_str(), L"</ul>", 4) == 0) return true;
    if (_wcsnicmp(line.c_str(), L"<ol", 3) == 0 || _wcsnicmp(line.c_str(), L"</ol>", 4) == 0) return true;
    if (_wcsnicmp(line.c_str(), L"<li", 3) == 0 || _wcsnicmp(line.c_str(), L"</li>", 4) == 0) return true;
    if (_wcsnicmp(line.c_str(), L"<table", 6) == 0 || _wcsnicmp(line.c_str(), L"</table>", 8) == 0) return true;
    if (_wcsnicmp(line.c_str(), L"<div", 4) == 0 || _wcsnicmp(line.c_str(), L"</div>", 6) == 0) return true;
    if (_wcsnicmp(line.c_str(), L"<blockquote", 11) == 0 || _wcsnicmp(line.c_str(), L"</blockquote>", 13) == 0)
        return true;
    if (_wcsnicmp(line.c_str(), L"<pre", 4) == 0 || _wcsnicmp(line.c_str(), L"</pre>", 6) == 0) return true;
    if (_wcsnicmp(line.c_str(), L"<hr", 3) == 0) return true;
    if (line.size() >= 4 &&
        (line[0] == L'<' && (line[1] == L'h' || line[1] == L'H') && line[2] >= L'1' && line[2] <= L'6'))
        return true;
    return false;
}
