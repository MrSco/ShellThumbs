// SPDX-License-Identifier: MIT
// SyntaxHighlighter.hpp: Language classification and token-run syntax highlighting for Markdown code blocks.
#pragma once

#include "../MarkdownTheme.h"
#include <string>
#include <string_view>
#include <vector>
#include <initializer_list>

/// Supported language tags for fenced code block syntax highlighting.
enum class CodeLang {
    Generic,
    Cpp,
    CSharp,
    Python,
    JavaScript,
    TypeScript,
    Rust,
    Go,
    Java,
    Json,
    HtmlXml,
    Css,
    Sql,
    Yaml,
    PowerShell,
    Batch,
    Bash,
    Ini,
    Kotlin,
    Diff
};

/// Token classification used to colorize code block runs.
enum class TokenType { Default, Keyword, Type, String, Number, Comment, Preprocessor, Operator, Punctuation, Function };

/// A single syntax-highlighted slice `[start, start + length)` within a code line.
struct TokenRun {
    int start{0};
    int length{0};
    TokenType type{TokenType::Default};
};

/// Maps a fenced code block language tag (e.g. `cpp`, `py`, `ts`) to a `CodeLang`.
static CodeLang GetLangFromTag(const std::wstring& rawTag) {
    if (rawTag.empty()) return CodeLang::Generic;
    size_t sp = rawTag.find_first_of(L" \t{");
    std::wstring tag = (sp != std::wstring::npos) ? rawTag.substr(0, sp) : rawTag;
    if (tag.empty()) return CodeLang::Generic;
    if (_wcsicmp(tag.c_str(), L"cpp") == 0 || _wcsicmp(tag.c_str(), L"c++") == 0 || _wcsicmp(tag.c_str(), L"c") == 0 ||
        _wcsicmp(tag.c_str(), L"h") == 0 || _wcsicmp(tag.c_str(), L"hpp") == 0)
        return CodeLang::Cpp;
    if (_wcsicmp(tag.c_str(), L"cs") == 0 || _wcsicmp(tag.c_str(), L"csharp") == 0) return CodeLang::CSharp;
    if (_wcsicmp(tag.c_str(), L"py") == 0 || _wcsicmp(tag.c_str(), L"python") == 0) return CodeLang::Python;
    if (_wcsicmp(tag.c_str(), L"js") == 0 || _wcsicmp(tag.c_str(), L"javascript") == 0 ||
        _wcsicmp(tag.c_str(), L"jsx") == 0)
        return CodeLang::JavaScript;
    if (_wcsicmp(tag.c_str(), L"ts") == 0 || _wcsicmp(tag.c_str(), L"typescript") == 0 ||
        _wcsicmp(tag.c_str(), L"tsx") == 0)
        return CodeLang::TypeScript;
    if (_wcsicmp(tag.c_str(), L"rs") == 0 || _wcsicmp(tag.c_str(), L"rust") == 0) return CodeLang::Rust;
    if (_wcsicmp(tag.c_str(), L"go") == 0) return CodeLang::Go;
    if (_wcsicmp(tag.c_str(), L"java") == 0) return CodeLang::Java;
    if (_wcsicmp(tag.c_str(), L"kt") == 0 || _wcsicmp(tag.c_str(), L"kotlin") == 0) return CodeLang::Kotlin;
    if (_wcsicmp(tag.c_str(), L"diff") == 0 || _wcsicmp(tag.c_str(), L"patch") == 0) return CodeLang::Diff;
    if (_wcsicmp(tag.c_str(), L"json") == 0 || _wcsicmp(tag.c_str(), L"jsonc") == 0) return CodeLang::Json;
    if (_wcsicmp(tag.c_str(), L"xml") == 0 || _wcsicmp(tag.c_str(), L"html") == 0 || _wcsicmp(tag.c_str(), L"svg") == 0)
        return CodeLang::HtmlXml;
    if (_wcsicmp(tag.c_str(), L"css") == 0 || _wcsicmp(tag.c_str(), L"scss") == 0) return CodeLang::Css;
    if (_wcsicmp(tag.c_str(), L"sql") == 0) return CodeLang::Sql;
    if (_wcsicmp(tag.c_str(), L"yaml") == 0 || _wcsicmp(tag.c_str(), L"yml") == 0) return CodeLang::Yaml;
    if (_wcsicmp(tag.c_str(), L"ps1") == 0 || _wcsicmp(tag.c_str(), L"powershell") == 0) return CodeLang::PowerShell;
    if (_wcsicmp(tag.c_str(), L"bat") == 0 || _wcsicmp(tag.c_str(), L"cmd") == 0 ||
        _wcsicmp(tag.c_str(), L"batch") == 0)
        return CodeLang::Batch;
    if (_wcsicmp(tag.c_str(), L"sh") == 0 || _wcsicmp(tag.c_str(), L"bash") == 0) return CodeLang::Bash;
    if (_wcsicmp(tag.c_str(), L"ini") == 0 || _wcsicmp(tag.c_str(), L"toml") == 0) return CodeLang::Ini;
    return CodeLang::Generic;
}

static bool MatchesWord(std::wstring_view word, const std::initializer_list<const wchar_t*>& list,
                        bool caseInsensitive = false) {
    for (const wchar_t* item : list) {
        if (caseInsensitive) {
            if (wcslen(item) == word.size() && _wcsnicmp(word.data(), item, word.size()) == 0) return true;
        } else {
            if (word.compare(item) == 0) return true;
        }
    }
    return false;
}

static bool IsIdentStart(wchar_t ch) {
    return (ch >= L'a' && ch <= L'z') || (ch >= L'A' && ch <= L'Z') || ch == L'_' || ch == L'$';
}

static bool IsIdentChar(wchar_t ch) {
    return IsIdentStart(ch) || (ch >= L'0' && ch <= L'9') || ch == L'-';
}

static bool IsDigit(wchar_t ch) {
    return ch >= L'0' && ch <= L'9';
}

/// Tokenizes a single line of code into `TokenRun`s, tracking multi-line comment state.
static std::vector<TokenRun> TokenizeLine(const std::wstring& line, CodeLang lang, bool& inMultiComment,
                                          int& /*bracketDepth*/) {
    std::vector<TokenRun> runs;
    int n = (int)line.size();
    if (n == 0) return runs;

    // Diff line-level highlighting
    if (lang == CodeLang::Diff) {
        if (line[0] == L'-' && line.compare(0, 3, L"---") != 0) {
            runs.push_back({0, n, TokenType::String});
            return runs;
        }
        if (line[0] == L'+' && line.compare(0, 3, L"+++") != 0) {
            runs.push_back({0, n, TokenType::Number});
            return runs;
        }
        if (line.compare(0, 2, L"@@") == 0) {
            runs.push_back({0, n, TokenType::Keyword});
            return runs;
        }
        runs.push_back({0, n, TokenType::Default});
        return runs;
    }

    int i = 0;

    if (inMultiComment) {
        int endPos = -1;
        if (lang == CodeLang::HtmlXml)
            endPos = (int)line.find(L"-->");
        else
            endPos = (int)line.find(L"*/");

        if (endPos != -1) {
            int len = endPos + (lang == CodeLang::HtmlXml ? 3 : 2);
            runs.push_back({0, len, TokenType::Comment});
            i = len;
            inMultiComment = false;
        } else {
            runs.push_back({0, n, TokenType::Comment});
            return runs;
        }
    }

    while (i < n) {
        wchar_t ch = line[i];

        if (ch == L' ' || ch == L'\t' || ch == L'\r' || ch == L'\n') {
            i++;
            continue;
        }

        // Single-line comments
        if ((ch == L'/' && i + 1 < n && line[i + 1] == L'/') && lang != CodeLang::Python && lang != CodeLang::Bash &&
            lang != CodeLang::PowerShell && lang != CodeLang::Sql) {
            runs.push_back({i, n - i, TokenType::Comment});
            break;
        }
        if (ch == L'#' && (lang == CodeLang::Python || lang == CodeLang::Bash || lang == CodeLang::PowerShell ||
                           lang == CodeLang::Yaml)) {
            runs.push_back({i, n - i, TokenType::Comment});
            break;
        }
        if (ch == L'-' && i + 1 < n && line[i + 1] == L'-' && (lang == CodeLang::Sql || lang == CodeLang::Generic)) {
            runs.push_back({i, n - i, TokenType::Comment});
            break;
        }

        // Multi-line comment start
        if (ch == L'/' && i + 1 < n && line[i + 1] == L'*') {
            int closePos = (int)line.find(L"*/", i + 2);
            if (closePos != -1) {
                runs.push_back({i, closePos + 2 - i, TokenType::Comment});
                i = closePos + 2;
            } else {
                runs.push_back({i, n - i, TokenType::Comment});
                inMultiComment = true;
                break;
            }
            continue;
        }

        // HTML/XML tags: <tag>, </tag>, <!DOCTYPE>
        if (lang == CodeLang::HtmlXml && ch == L'<') {
            int start = i;
            i++;
            if (i < n && (line[i] == L'/' || line[i] == L'!')) i++;
            runs.push_back({start, i - start, TokenType::Punctuation});
            if (i < n && IsIdentStart(line[i])) {
                int tagStart = i;
                while (i < n && IsIdentChar(line[i]))
                    i++;
                runs.push_back({tagStart, i - tagStart, TokenType::Keyword});
            }
            continue;
        }

        // CSS class selector (.card) or hex color (#333)
        if (lang == CodeLang::Css && ch == L'.' && i + 1 < n && IsIdentStart(line[i + 1])) {
            int start = i;
            i++;
            while (i < n && IsIdentChar(line[i]))
                i++;
            runs.push_back({start, i - start, TokenType::Function});
            continue;
        }
        if (lang == CodeLang::Css && ch == L'#' && i + 1 < n &&
            (IsDigit(line[i + 1]) || (line[i + 1] >= L'a' && line[i + 1] <= L'f') ||
             (line[i + 1] >= L'A' && line[i + 1] <= L'F'))) {
            int start = i;
            i++;
            while (i < n &&
                   (IsDigit(line[i]) || (line[i] >= L'a' && line[i] <= L'f') || (line[i] >= L'A' && line[i] <= L'F')))
                i++;
            runs.push_back({start, i - start, TokenType::Number});
            continue;
        }

        // Strings
        if (ch == L'\"' || ch == L'\'' || ch == L'`') {
            wchar_t quote = ch;
            int start = i;
            i++;
            while (i < n) {
                if (line[i] == L'\\' && i + 1 < n) {
                    i += 2;
                } else if (line[i] == quote) {
                    i++;
                    break;
                } else {
                    i++;
                }
            }
            TokenType strType = TokenType::String;
            if (lang == CodeLang::Json) {
                int k = i;
                while (k < n && (line[k] == L' ' || line[k] == L'\t'))
                    k++;
                if (k < n && line[k] == L':') strType = TokenType::Type;
            }
            runs.push_back({start, i - start, strType});
            continue;
        }

        // Numbers
        if (IsDigit(ch) || (ch == L'.' && i + 1 < n && IsDigit(line[i + 1]))) {
            int start = i;
            if (ch == L'0' && i + 1 < n && (line[i + 1] == L'x' || line[i + 1] == L'X')) {
                i += 2;
                while (i < n && (IsDigit(line[i]) || (line[i] >= L'a' && line[i] <= L'f') ||
                                 (line[i] >= L'A' && line[i] <= L'F')))
                    i++;
            } else {
                while (i < n &&
                       (IsDigit(line[i]) || line[i] == L'.' || line[i] == L'f' || line[i] == L'u' || line[i] == L'l'))
                    i++;
            }
            runs.push_back({start, i - start, TokenType::Number});
            continue;
        }

        // Identifiers & Keywords
        if (IsIdentStart(ch)) {
            int start = i;
            while (i < n && IsIdentChar(line[i]))
                i++;
            std::wstring_view word(&line[start], i - start);

            TokenType type = TokenType::Default;
            if (lang == CodeLang::Sql &&
                MatchesWord(word, {L"SELECT", L"FROM",   L"WHERE",  L"GROUP", L"BY",     L"ORDER", L"DESC",   L"ASC",
                                   L"AS",     L"AND",    L"OR",     L"NOT",   L"IN",     L"IS",    L"NULL",   L"JOIN",
                                   L"LEFT",   L"RIGHT",  L"INNER",  L"ON",    L"INSERT", L"INTO",  L"VALUES", L"UPDATE",
                                   L"SET",    L"DELETE", L"CREATE", L"TABLE", L"LIMIT"},
                            true)) {
                type = TokenType::Keyword;
            } else if (lang == CodeLang::Sql &&
                       MatchesWord(word, {L"COUNT", L"SUM", L"AVG", L"MIN", L"MAX", L"COALESCE"}, true)) {
                type = TokenType::Type;
            } else if ((lang == CodeLang::Yaml || lang == CodeLang::Css) && i < n && line[i] == L':') {
                type = TokenType::Type;
            } else if (MatchesWord(word, {L"if",      L"else",     L"for",     L"while",     L"do",     L"switch",
                                          L"case",    L"default",  L"break",   L"continue",  L"return", L"class",
                                          L"struct",  L"public",   L"private", L"protected", L"const",  L"static",
                                          L"virtual", L"override", L"final",   L"new",       L"delete", L"try",
                                          L"catch",   L"throw",    L"import",  L"export",    L"from",   L"as",
                                          L"def",     L"fn",       L"let",     L"var",       L"val",    L"fun",
                                          L"in",      L"async",    L"await",   L"function",  L"true",   L"false",
                                          L"null",    L"None",     L"True",    L"False",     L"echo",   L"done"})) {
                type = TokenType::Keyword;
            } else if (MatchesWord(word, {L"int", L"float", L"double", L"char", L"bool", L"void", L"auto", L"string",
                                          L"wstring", L"size_t", L"uint8_t", L"int32_t", L"int64_t", L"range", L"print",
                                          L"println", L"listOf", L"forEach"})) {
                type = TokenType::Type;
            } else if (i < n && line[i] == L'(') {
                type = TokenType::Function;
            }

            runs.push_back({start, i - start, type});
            continue;
        }

        // Default operator/punctuation
        runs.push_back({i, 1, TokenType::Punctuation});
        i++;
    }

    return runs;
}

/// Resolves the theme `COLORREF` for a given `TokenType`.
static COLORREF GetTokenColor(TokenType type, const MarkdownTheme& th) {
    if (th.isDark) {
        switch (type) {
        case TokenType::Keyword:
            return RGB(86, 156, 214); // VS Code Blue
        case TokenType::Type:
            return RGB(78, 201, 176); // Teal
        case TokenType::String:
            return RGB(206, 145, 120); // Warm orange
        case TokenType::Number:
            return RGB(181, 206, 168); // Soft green
        case TokenType::Comment:
            return RGB(106, 153, 85); // Muted green
        case TokenType::Preprocessor:
            return RGB(155, 155, 155); // Gray
        case TokenType::Function:
            return RGB(220, 220, 170); // Pale yellow
        case TokenType::Operator:
            return RGB(212, 212, 212);
        case TokenType::Punctuation:
            return RGB(180, 180, 180);
        default:
            return th.textPrimary;
        }
    } else {
        switch (type) {
        case TokenType::Keyword:
            return RGB(0, 0, 255); // VS Code Blue
        case TokenType::Type:
            return RGB(38, 127, 153); // Teal
        case TokenType::String:
            return RGB(163, 21, 21); // Dark red
        case TokenType::Number:
            return RGB(9, 134, 88); // Green
        case TokenType::Comment:
            return RGB(0, 128, 0); // Green
        case TokenType::Preprocessor:
            return RGB(111, 111, 111); // Gray
        case TokenType::Function:
            return RGB(121, 94, 38); // Brown-gold
        case TokenType::Operator:
            return RGB(56, 58, 66);
        case TokenType::Punctuation:
            return RGB(90, 90, 90);
        default:
            return th.textPrimary;
        }
    }
}
