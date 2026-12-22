// SPDX-License-Identifier: MIT
// LocalImagePath.hpp: Which files a Markdown document may show pictures from.
#pragma once

#include <windows.h>

#include <shlwapi.h>

#include <cwctype>
#include <string>
#include <utility>

// Where a picture named by the document is, or "" if it may not be opened. Only paths relative to the document
// count: "//server/share/x.png" would make Windows sign in to a server of the author's choosing, and drives,
// devices and pipes are no business of a document's either.
inline std::wstring ResolveLocalImagePath(const std::wstring& baseDir, const std::wstring& rawPath) {
    if (rawPath.empty() || baseDir.empty()) return L"";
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

    if (p.empty() || p[0] == L'\\' || p.find_first_of(L":*?\"<>|") != std::wstring::npos) return L"";
    for (wchar_t c : p)
        if (c < 32) return L"";

    if (PathIsRelativeW(p.c_str())) {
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
    return L"";
}
