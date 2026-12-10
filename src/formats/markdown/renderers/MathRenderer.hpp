// SPDX-License-Identifier: MIT
// MathRenderer.hpp: Native Direct2D/DirectWrite LaTeX math parser, box layout engine, and renderer.
#pragma once

#include "../MarkdownTypes.h"

namespace ShellThumbsMath {

struct MathBox {
    enum class Kind { Empty, Text, Row, Frac, Sqrt, SupSub, BigOpLimits, Delimited, Grid };
    Kind kind{Kind::Empty};
    float w{0.0f};
    float asc{0.0f};
    float desc{0.0f};
    std::wstring text;
    float fontSize{16.0f};
    bool italic{false};
    bool isBigOp{false};
    bool isIntegral{false};
    wchar_t delimLeft{0};
    wchar_t delimRight{0};
    bool gridIsAligned{false};
    int gridRows{0};
    int gridCols{0};
    std::vector<MathBox> children;
    std::vector<float> colWidths;
    std::vector<float> rowAsc;
    std::vector<float> rowDesc;

    float h() const { return asc + desc; }
};

struct MathCtx {
    IDWriteFactory* dwrite{nullptr};
    ID2D1RenderTarget* dc{nullptr};
    ID2D1SolidColorBrush* brush{nullptr};
    std::unordered_map<uint64_t, ComPtr<IDWriteTextFormat>> fmtCache;

    IDWriteTextFormat* GetFmt(float size, bool italic) {
        uint64_t key = (uint64_t)(int)std::lround(size * 10.0f) | (italic ? (1ULL << 32) : 0ULL);
        auto it = fmtCache.find(key);
        if (it != fmtCache.end()) return it->second.Get();
        ComPtr<IDWriteTextFormat> fmt;
        dwrite->CreateTextFormat(L"Cambria Math", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                 italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL,
                                 DWRITE_FONT_STRETCH_NORMAL, size, L"en-us", &fmt);
        if (!fmt) {
            dwrite->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                     italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL,
                                     DWRITE_FONT_STRETCH_NORMAL, size, L"en-us", &fmt);
        }
        if (fmt) fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        fmtCache[key] = fmt;
        return fmt.Get();
    }

    void MeasureText(const std::wstring& txt, float size, bool italic, float& outW, float& outAsc, float& outDesc) {
        if (txt.empty() || !dwrite) {
            outW = 0.0f;
            outAsc = size * 0.8f;
            outDesc = size * 0.25f;
            return;
        }
        IDWriteTextFormat* fmt = GetFmt(size, italic);
        ComPtr<IDWriteTextLayout> tl;
        dwrite->CreateTextLayout(txt.c_str(), (UINT32)txt.size(), fmt, 4000.0f, 400.0f, &tl);
        if (!tl) {
            outW = txt.size() * size * 0.55f;
            outAsc = size * 0.8f;
            outDesc = size * 0.25f;
            return;
        }
        DWRITE_TEXT_METRICS tm{};
        tl->GetMetrics(&tm);
        DWRITE_LINE_METRICS lm{};
        UINT32 count = 0;
        tl->GetLineMetrics(&lm, 1, &count);
        outW = tm.widthIncludingTrailingWhitespace;
        if (count > 0 && lm.height > 0.0f) {
            outAsc = lm.baseline;
            outDesc = lm.height - lm.baseline;
        } else {
            outAsc = size * 0.8f;
            outDesc = size * 0.25f;
        }
    }
};

static const std::unordered_map<std::wstring, std::wstring>& GetLatexSymbolMap() {
    static const std::unordered_map<std::wstring, std::wstring> m = {
        // Lowercase Greek
        {L"alpha", L"\x03B1"},
        {L"beta", L"\x03B2"},
        {L"gamma", L"\x03B3"},
        {L"delta", L"\x03B4"},
        {L"epsilon", L"\x03B5"},
        {L"varepsilon", L"\x03B5"},
        {L"zeta", L"\x03B6"},
        {L"eta", L"\x03B7"},
        {L"theta", L"\x03B8"},
        {L"vartheta", L"\x03D1"},
        {L"iota", L"\x03B9"},
        {L"kappa", L"\x03BA"},
        {L"lambda", L"\x03BB"},
        {L"mu", L"\x03BC"},
        {L"nu", L"\x03BD"},
        {L"xi", L"\x03BE"},
        {L"pi", L"\x03C0"},
        {L"rho", L"\x03C1"},
        {L"sigma", L"\x03C3"},
        {L"varsigma", L"\x03C2"},
        {L"tau", L"\x03C4"},
        {L"upsilon", L"\x03C5"},
        {L"phi", L"\x03C6"},
        {L"varphi", L"\x03D5"},
        {L"chi", L"\x03C7"},
        {L"psi", L"\x03C8"},
        {L"omega", L"\x03C9"},
        // Uppercase Greek
        {L"Gamma", L"\x0393"},
        {L"Delta", L"\x0394"},
        {L"Theta", L"\x0398"},
        {L"Lambda", L"\x039B"},
        {L"Xi", L"\x039E"},
        {L"Pi", L"\x03A0"},
        {L"Sigma", L"\x03A3"},
        {L"Upsilon", L"\x03A5"},
        {L"Phi", L"\x03A6"},
        {L"Psi", L"\x03A8"},
        {L"Omega", L"\x03A9"},
        // Operators & Relations
        {L"pm", L"\x00B1"},
        {L"mp", L"\x2213"},
        {L"times", L"\x00D7"},
        {L"div", L"\x00F7"},
        {L"cdot", L"\x22C5"},
        {L"ast", L"\x2217"},
        {L"star", L"\x22C6"},
        {L"circ", L"\x2218"},
        {L"bullet", L"\x2022"},
        {L"leq", L"\x2264"},
        {L"le", L"\x2264"},
        {L"geq", L"\x2265"},
        {L"ge", L"\x2265"},
        {L"neq", L"\x2260"},
        {L"ne", L"\x2260"},
        {L"approx", L"\x2248"},
        {L"equiv", L"\x2261"},
        {L"sim", L"\x223C"},
        {L"simeq", L"\x2243"},
        {L"cong", L"\x2245"},
        {L"propto", L"\x221D"},
        {L"subset", L"\x2282"},
        {L"supset", L"\x2283"},
        {L"subseteq", L"\x2286"},
        {L"supseteq", L"\x2287"},
        {L"in", L"\x2208"},
        {L"notin", L"\x2209"},
        {L"ni", L"\x220B"},
        {L"cup", L"\x222A"},
        {L"cap", L"\x2229"},
        {L"setminus", L"\x2216"},
        {L"oplus", L"\x2295"},
        {L"otimes", L"\x2297"},
        {L"perp", L"\x22A5"},
        {L"parallel", L"\x2225"},
        // Arrows
        {L"to", L"\x2192"},
        {L"rightarrow", L"\x2192"},
        {L"leftarrow", L"\x2190"},
        {L"leftrightarrow", L"\x2194"},
        {L"Rightarrow", L"\x21D2"},
        {L"Leftarrow", L"\x21D0"},
        {L"Leftrightarrow", L"\x21D4"},
        {L"mapsto", L"\x21A6"},
        // Misc
        {L"infty", L"\x221E"},
        {L"partial", L"\x2202"},
        {L"nabla", L"\x2207"},
        {L"forall", L"\x2200"},
        {L"exists", L"\x2203"},
        {L"neg", L"\x00AC"},
        {L"emptyset", L"\x2205"},
        {L"varnothing", L"\x2205"},
        {L"angle", L"\x2220"},
        {L"ldots", L"\x2026"},
        {L"cdots", L"\x22EF"},
        {L"vdots", L"\x22EE"},
        {L"ddots", L"\x22F1"},
        {L"prime", L"\x2032"},
        {L"degree", L"\x00B0"},
        // Spaces
        {L",", L"\x2009"},
        {L":", L"\x2005"},
        {L";", L"\x2004"},
        {L" ", L" "},
        {L"quad", L"  "},
        {L"qquad", L"    "},
        {L"!", L""},
        // Escapes
        {L"{", L"{"},
        {L"}", L"}"},
        {L"%", L"%"},
        {L"$", L"$"},
        {L"&", L"&"},
        {L"_", L"_"},
        {L"#", L"#"},
    };
    return m;
}

class LatexParser {
    const std::wstring& src;
    size_t pos{0};
    MathCtx& ctx;

    void SkipWs() {
        while (pos < src.size() && iswspace(src[pos]))
            ++pos;
    }

    std::wstring ReadBracedRaw() {
        SkipWs();
        if (pos >= src.size()) return L"";
        if (src[pos] != L'{') {
            if (src[pos] == L'\\') {
                size_t start = pos++;
                while (pos < src.size() && iswalpha(src[pos]))
                    ++pos;
                if (pos == start + 1 && pos < src.size()) ++pos;
                return src.substr(start, pos - start);
            }
            return std::wstring(1, src[pos++]);
        }
        ++pos; // skip '{'
        int depth = 1;
        size_t start = pos;
        while (pos < src.size() && depth > 0) {
            if (src[pos] == L'\\' && pos + 1 < src.size()) {
                pos += 2;
                continue;
            }
            if (src[pos] == L'{')
                ++depth;
            else if (src[pos] == L'}')
                --depth;
            if (depth > 0) ++pos;
        }
        std::wstring inner = src.substr(start, pos - start);
        if (pos < src.size() && src[pos] == L'}') ++pos;
        return inner;
    }

    MathBox MakeText(const std::wstring& t, float sz, bool italic) {
        MathBox b;
        b.kind = MathBox::Kind::Text;
        b.text = t;
        b.fontSize = sz;
        b.italic = italic;
        ctx.MeasureText(t, sz, italic, b.w, b.asc, b.desc);
        return b;
    }

    MathBox MakeRow(std::vector<MathBox> items, float sz) {
        if (items.empty()) {
            MathBox e;
            e.kind = MathBox::Kind::Empty;
            e.asc = sz * 0.7f;
            e.desc = sz * 0.2f;
            return e;
        }
        if (items.size() == 1) return std::move(items[0]);
        MathBox r;
        r.kind = MathBox::Kind::Row;
        r.fontSize = sz;
        for (auto& c : items) {
            r.w += c.w;
            if (c.asc > r.asc) r.asc = c.asc;
            if (c.desc > r.desc) r.desc = c.desc;
        }
        r.children = std::move(items);
        return r;
    }

    MathBox ParseSubExpr(const std::wstring& sub, float sz, bool displayMode) {
        LatexParser p(sub, ctx);
        return p.ParseSequence(sz, displayMode);
    }

    MathBox ParseAtom(float sz, bool displayMode) {
        SkipWs();
        if (pos >= src.size()) return MathBox{};

        wchar_t ch = src[pos];
        if (ch == L'{') {
            std::wstring inner = ReadBracedRaw();
            return ParseSubExpr(inner, sz, displayMode);
        }

        if (ch == L'\\') {
            ++pos;
            if (pos >= src.size()) return MathBox{};
            std::wstring cmd;
            if (iswalpha(src[pos])) {
                while (pos < src.size() && iswalpha(src[pos]))
                    cmd += src[pos++];
            } else {
                cmd = std::wstring(1, src[pos++]);
            }

            if (cmd == L"frac" || cmd == L"dfrac" || cmd == L"tfrac") {
                float childSz = (cmd == L"tfrac" || !displayMode) ? sz * 0.80f : sz * 0.88f;
                std::wstring numRaw = ReadBracedRaw();
                std::wstring denRaw = ReadBracedRaw();
                MathBox num = ParseSubExpr(numRaw, childSz, false);
                MathBox den = ParseSubExpr(denRaw, childSz, false);
                MathBox f;
                f.kind = MathBox::Kind::Frac;
                f.fontSize = sz;
                f.w = (std::max)(num.w, den.w) + 8.0f;
                float axis = sz * 0.28f;
                float gap = 3.0f;
                f.asc = axis + gap + num.h();
                f.desc = (std::max)(0.0f, den.h() + gap - axis);
                f.children.push_back(std::move(num));
                f.children.push_back(std::move(den));
                return f;
            }

            if (cmd == L"sqrt") {
                SkipWs();
                if (pos < src.size() && src[pos] == L'[') {
                    // Skip optional root index [n] for simplicity or prepend small
                    size_t endBr = src.find(L']', pos + 1);
                    if (endBr != std::wstring::npos) pos = endBr + 1;
                }
                std::wstring radRaw = ReadBracedRaw();
                MathBox rad = ParseSubExpr(radRaw, sz, displayMode);
                MathBox s;
                s.kind = MathBox::Kind::Sqrt;
                s.fontSize = sz;
                float radLead = sz * 0.65f;
                float topPad = 4.0f;
                s.w = radLead + rad.w + 4.0f;
                s.asc = rad.asc + topPad;
                s.desc = rad.desc + 1.5f;
                s.children.push_back(std::move(rad));
                return s;
            }

            if (cmd == L"begin") {
                std::wstring env = ReadBracedRaw();
                std::wstring endTag = L"\\end{" + env + L"}";
                size_t endPos = src.find(endTag, pos);
                std::wstring body = (endPos != std::wstring::npos) ? src.substr(pos, endPos - pos) : src.substr(pos);
                pos = (endPos != std::wstring::npos) ? (endPos + endTag.size()) : src.size();

                // Split rows by "\\"
                std::vector<std::wstring> rowStrs;
                size_t rStart = 0;
                for (size_t k = 0; k < body.size(); ++k) {
                    if (k + 1 < body.size() && body[k] == L'\\' && body[k + 1] == L'\\') {
                        rowStrs.push_back(body.substr(rStart, k - rStart));
                        k += 1;
                        rStart = k + 1;
                    }
                }
                rowStrs.push_back(body.substr(rStart));

                MathBox grid;
                grid.kind = MathBox::Kind::Grid;
                grid.fontSize = sz;
                grid.gridIsAligned = (env == L"aligned" || env == L"align" || env == L"align*" || env == L"cases");
                int maxCols = 0;
                std::vector<std::vector<MathBox>> rows;
                for (const auto& rs : rowStrs) {
                    // Trim whitespace; skip empty trailing row
                    size_t f = rs.find_first_not_of(L" \t\r\n");
                    if (f == std::wstring::npos && &rs == &rowStrs.back() && !rows.empty()) continue;
                    std::vector<MathBox> cols;
                    size_t cStart = 0;
                    for (size_t k = 0; k < rs.size(); ++k) {
                        if (rs[k] == L'&' && (k == 0 || rs[k - 1] != L'\\')) {
                            cols.push_back(ParseSubExpr(rs.substr(cStart, k - cStart), sz, displayMode));
                            cStart = k + 1;
                        }
                    }
                    cols.push_back(ParseSubExpr(rs.substr(cStart), sz, displayMode));
                    if ((int)cols.size() > maxCols) maxCols = (int)cols.size();
                    rows.push_back(std::move(cols));
                }
                grid.gridRows = (int)rows.size();
                grid.gridCols = maxCols;
                grid.colWidths.assign(maxCols, 0.0f);
                grid.rowAsc.assign(grid.gridRows, 0.0f);
                grid.rowDesc.assign(grid.gridRows, 0.0f);
                for (int r = 0; r < grid.gridRows; ++r) {
                    for (int c = 0; c < maxCols; ++c) {
                        MathBox cell = (c < (int)rows[r].size()) ? std::move(rows[r][c]) : MathBox{};
                        if (cell.w > grid.colWidths[c]) grid.colWidths[c] = cell.w;
                        if (cell.asc > grid.rowAsc[r]) grid.rowAsc[r] = cell.asc;
                        if (cell.desc > grid.rowDesc[r]) grid.rowDesc[r] = cell.desc;
                        grid.children.push_back(std::move(cell));
                    }
                }
                float colGap = grid.gridIsAligned ? 4.0f : 14.0f;
                float rowGap = 6.0f;
                float totalW = 0.0f;
                for (int c = 0; c < maxCols; ++c) {
                    totalW += grid.colWidths[c];
                    if (c + 1 < maxCols) totalW += colGap;
                }
                float totalH = 0.0f;
                for (int r = 0; r < grid.gridRows; ++r) {
                    totalH += grid.rowAsc[r] + grid.rowDesc[r];
                    if (r + 1 < grid.gridRows) totalH += rowGap;
                }
                grid.w = totalW;
                float axis = sz * 0.28f;
                grid.asc = totalH * 0.5f + axis;
                grid.desc = totalH * 0.5f - axis;

                wchar_t dL = 0, dR = 0;
                if (env == L"bmatrix") {
                    dL = L'[';
                    dR = L']';
                } else if (env == L"pmatrix") {
                    dL = L'(';
                    dR = L')';
                } else if (env == L"vmatrix") {
                    dL = L'|';
                    dR = L'|';
                } else if (env == L"Bmatrix") {
                    dL = L'{';
                    dR = L'}';
                } else if (env == L"cases") {
                    dL = L'{';
                    dR = 0;
                }

                if (dL || dR) {
                    MathBox wrap;
                    wrap.kind = MathBox::Kind::Delimited;
                    wrap.fontSize = sz;
                    wrap.delimLeft = dL;
                    wrap.delimRight = dR;
                    float padL = dL ? 10.0f : 0.0f;
                    float padR = dR ? 10.0f : 0.0f;
                    wrap.w = padL + grid.w + padR;
                    wrap.asc = grid.asc + 2.0f;
                    wrap.desc = grid.desc + 2.0f;
                    wrap.children.push_back(std::move(grid));
                    return wrap;
                }
                return grid;
            }

            if (cmd == L"text" || cmd == L"mathrm" || cmd == L"mathbf" || cmd == L"operatorname") {
                std::wstring txt = ReadBracedRaw();
                return MakeText(txt, sz, false);
            }

            if (cmd == L"left" || cmd == L"right") {
                SkipWs();
                if (pos < src.size()) {
                    wchar_t d = src[pos++];
                    if (d == L'.') return MathBox{};
                    return MakeText(std::wstring(1, d), sz, false);
                }
                return MathBox{};
            }

            if (cmd == L"int" || cmd == L"iint" || cmd == L"oint") {
                std::wstring sym = (cmd == L"iint") ? L"\x222C" : (cmd == L"oint" ? L"\x222E" : L"\x222B");
                MathBox b = MakeText(sym, displayMode ? sz * 1.45f : sz * 1.15f, false);
                b.isIntegral = true;
                b.w += 2.0f;
                return b;
            }

            if (cmd == L"sum" || cmd == L"prod" || cmd == L"bigcup" || cmd == L"bigcap") {
                std::wstring sym = (cmd == L"sum")
                                       ? L"\x2211"
                                       : (cmd == L"prod" ? L"\x220F" : (cmd == L"bigcup" ? L"\x22C3" : L"\x22C2"));
                MathBox b = MakeText(sym, displayMode ? sz * 1.45f : sz * 1.15f, false);
                b.isBigOp = displayMode;
                return b;
            }

            if (cmd == L"sin" || cmd == L"cos" || cmd == L"tan" || cmd == L"log" || cmd == L"ln" || cmd == L"exp" ||
                cmd == L"lim" || cmd == L"max" || cmd == L"min" || cmd == L"det") {
                MathBox b = MakeText(cmd, sz, false);
                b.isBigOp = (cmd == L"lim" && displayMode);
                b.w += 3.0f;
                return b;
            }

            const auto& symMap = GetLatexSymbolMap();
            auto it = symMap.find(cmd);
            if (it != symMap.end()) {
                bool padOp = (cmd == L"pm" || cmd == L"mp" || cmd == L"times" || cmd == L"div" || cmd == L"leq" ||
                              cmd == L"le" || cmd == L"geq" || cmd == L"ge" || cmd == L"neq" || cmd == L"ne" ||
                              cmd == L"approx" || cmd == L"equiv" || cmd == L"to" || cmd == L"rightarrow");
                MathBox b = MakeText(it->second, sz, false);
                if (padOp) b.w += 6.0f;
                return b;
            }

            return MakeText(cmd, sz, false);
        }

        // Regular character
        ++pos;
        if (ch == L'+' || ch == L'-' || ch == L'=' || ch == L'<' || ch == L'>') {
            std::wstring s = (ch == L'-') ? L"\x2212" : std::wstring(1, ch);
            MathBox b = MakeText(s, sz, false);
            b.w += 6.0f;
            return b;
        }
        bool isLetter = iswalpha(ch) != 0;
        return MakeText(std::wstring(1, ch), sz, isLetter);
    }

  public:
    LatexParser(const std::wstring& s, MathCtx& c) : src(s), ctx(c) {}

    MathBox ParseSequence(float sz, bool displayMode) {
        std::vector<MathBox> items;
        while (pos < src.size()) {
            SkipWs();
            if (pos >= src.size()) break;
            if (src[pos] == L'}') break;

            MathBox atom = ParseAtom(sz, displayMode);
            if (atom.kind == MathBox::Kind::Empty && atom.w == 0.0f) continue;

            // Check for _ and ^ attachments
            MathBox supBox, subBox;
            bool hasSup = false, hasSub = false;
            while (true) {
                SkipWs();
                if (pos < src.size() && src[pos] == L'^' && !hasSup) {
                    ++pos;
                    std::wstring raw = ReadBracedRaw();
                    supBox = ParseSubExpr(raw, sz * 0.68f, false);
                    hasSup = true;
                } else if (pos < src.size() && src[pos] == L'_' && !hasSub) {
                    ++pos;
                    std::wstring raw = ReadBracedRaw();
                    subBox = ParseSubExpr(raw, sz * 0.68f, false);
                    hasSub = true;
                } else {
                    break;
                }
            }

            if (hasSup || hasSub) {
                if (atom.isBigOp) {
                    MathBox op;
                    op.kind = MathBox::Kind::BigOpLimits;
                    op.fontSize = sz;
                    op.w = (std::max)({atom.w, supBox.w, subBox.w}) + 4.0f;
                    op.asc = atom.asc + (hasSup ? (supBox.h() + 2.0f) : 0.0f);
                    op.desc = atom.desc + (hasSub ? (subBox.h() + 2.0f) : 0.0f);
                    op.children.push_back(std::move(atom));
                    op.children.push_back(std::move(supBox));
                    op.children.push_back(std::move(subBox));
                    items.push_back(std::move(op));
                } else {
                    MathBox ss;
                    ss.kind = MathBox::Kind::SupSub;
                    ss.fontSize = sz;
                    float supShift = atom.asc * 0.48f;
                    float subShift = atom.desc * 0.35f + (hasSub ? subBox.asc * 0.55f : 0.0f);
                    float rightW = (std::max)(hasSup ? supBox.w : 0.0f, hasSub ? subBox.w : 0.0f);
                    ss.w = atom.w + rightW + 1.0f;
                    ss.asc = (std::max)(atom.asc, hasSup ? (supShift + supBox.asc) : 0.0f);
                    ss.desc = (std::max)(atom.desc, hasSub ? (subShift + subBox.desc) : 0.0f);
                    ss.children.push_back(std::move(atom));
                    ss.children.push_back(std::move(supBox));
                    ss.children.push_back(std::move(subBox));
                    items.push_back(std::move(ss));
                }
            } else {
                items.push_back(std::move(atom));
            }
        }
        return MakeRow(std::move(items), sz);
    }
};

static void DrawMathBox(MathCtx& ctx, const MathBox& b, float x, float baselineY) {
    if (!ctx.dc || !ctx.brush) return;
    switch (b.kind) {
    case MathBox::Kind::Empty:
        break;
    case MathBox::Kind::Text: {
        if (b.text.empty()) break;
        IDWriteTextFormat* fmt = ctx.GetFmt(b.fontSize, b.italic);
        float tw = 0, ta = 0, td = 0;
        ctx.MeasureText(b.text, b.fontSize, b.italic, tw, ta, td);
        float dx = x + (b.w - tw) * 0.5f;
        D2D1_RECT_F r = D2D1::RectF(dx, baselineY - b.asc, dx + tw + 40.0f, baselineY + b.desc + 20.0f);
        ctx.dc->DrawText(b.text.c_str(), (UINT32)b.text.size(), fmt, &r, ctx.brush);
        break;
    }
    case MathBox::Kind::Row: {
        float cx = x;
        for (const auto& c : b.children) {
            DrawMathBox(ctx, c, cx, baselineY);
            cx += c.w;
        }
        break;
    }
    case MathBox::Kind::Frac: {
        const auto& num = b.children[0];
        const auto& den = b.children[1];
        float axis = b.fontSize * 0.28f;
        float barY = baselineY - axis;
        float gap = 3.0f;
        DrawMathBox(ctx, num, x + (b.w - num.w) * 0.5f, barY - gap - num.desc);
        ctx.dc->DrawLine(D2D1::Point2F(x + 2.0f, barY), D2D1::Point2F(x + b.w - 2.0f, barY), ctx.brush, 1.2f);
        DrawMathBox(ctx, den, x + (b.w - den.w) * 0.5f, barY + gap + den.asc);
        break;
    }
    case MathBox::Kind::Sqrt: {
        const auto& rad = b.children[0];
        float radLead = b.fontSize * 0.65f;
        float topY = baselineY - b.asc + 1.5f;
        float botY = baselineY + b.desc - 1.5f;
        float midY = (topY + botY) * 0.55f;
        ctx.dc->DrawLine(D2D1::Point2F(x + 1.0f, midY), D2D1::Point2F(x + radLead * 0.35f, midY - 2.0f), ctx.brush,
                         1.2f);
        ctx.dc->DrawLine(D2D1::Point2F(x + radLead * 0.35f, midY - 2.0f), D2D1::Point2F(x + radLead * 0.62f, botY),
                         ctx.brush, 1.6f);
        ctx.dc->DrawLine(D2D1::Point2F(x + radLead * 0.62f, botY), D2D1::Point2F(x + radLead - 1.0f, topY), ctx.brush,
                         1.2f);
        ctx.dc->DrawLine(D2D1::Point2F(x + radLead - 1.0f, topY), D2D1::Point2F(x + b.w - 1.0f, topY), ctx.brush, 1.2f);
        DrawMathBox(ctx, rad, x + radLead, baselineY);
        break;
    }
    case MathBox::Kind::SupSub: {
        const auto& base = b.children[0];
        const auto& sup = b.children[1];
        const auto& sub = b.children[2];
        DrawMathBox(ctx, base, x, baselineY);
        if (sup.kind != MathBox::Kind::Empty) {
            float supBaseY = baselineY - base.asc * 0.48f;
            DrawMathBox(ctx, sup, x + base.w, supBaseY);
        }
        if (sub.kind != MathBox::Kind::Empty) {
            float subBaseY = baselineY + base.desc * 0.35f + sub.asc * 0.55f;
            DrawMathBox(ctx, sub, x + base.w, subBaseY);
        }
        break;
    }
    case MathBox::Kind::BigOpLimits: {
        const auto& op = b.children[0];
        const auto& sup = b.children[1];
        const auto& sub = b.children[2];
        DrawMathBox(ctx, op, x + (b.w - op.w) * 0.5f, baselineY);
        if (sup.kind != MathBox::Kind::Empty) {
            float supBaseY = baselineY - op.asc - 2.0f - sup.desc;
            DrawMathBox(ctx, sup, x + (b.w - sup.w) * 0.5f, supBaseY);
        }
        if (sub.kind != MathBox::Kind::Empty) {
            float subBaseY = baselineY + op.desc + 2.0f + sub.asc;
            DrawMathBox(ctx, sub, x + (b.w - sub.w) * 0.5f, subBaseY);
        }
        break;
    }
    case MathBox::Kind::Delimited: {
        const auto& inner = b.children[0];
        float topY = baselineY - b.asc + 1.0f;
        float botY = baselineY + b.desc - 1.0f;
        float padL = b.delimLeft ? 10.0f : 0.0f;
        auto drawDelim = [&](wchar_t d, float dx, bool isLeft) {
            if (!d) return;
            if (d == L'[') {
                float arm = 5.0f;
                float vx = isLeft ? (dx + 3.0f) : (dx + 7.0f);
                float tipX = isLeft ? (vx + arm) : (vx - arm);
                ctx.dc->DrawLine(D2D1::Point2F(tipX, topY), D2D1::Point2F(vx, topY), ctx.brush, 1.4f);
                ctx.dc->DrawLine(D2D1::Point2F(vx, topY), D2D1::Point2F(vx, botY), ctx.brush, 1.4f);
                ctx.dc->DrawLine(D2D1::Point2F(vx, botY), D2D1::Point2F(tipX, botY), ctx.brush, 1.4f);
            } else if (d == L']') {
                float arm = 5.0f;
                float vx = dx + 7.0f;
                ctx.dc->DrawLine(D2D1::Point2F(vx - arm, topY), D2D1::Point2F(vx, topY), ctx.brush, 1.4f);
                ctx.dc->DrawLine(D2D1::Point2F(vx, topY), D2D1::Point2F(vx, botY), ctx.brush, 1.4f);
                ctx.dc->DrawLine(D2D1::Point2F(vx, botY), D2D1::Point2F(vx - arm, botY), ctx.brush, 1.4f);
            } else if (d == L'|') {
                ctx.dc->DrawLine(D2D1::Point2F(dx + 5.0f, topY), D2D1::Point2F(dx + 5.0f, botY), ctx.brush, 1.4f);
            } else if (d == L'(' || d == L')') {
                float midY = (topY + botY) * 0.5f;
                float vx = (d == L'(') ? (dx + 7.0f) : (dx + 3.0f);
                float ctrlX = (d == L'(') ? (dx + 1.0f) : (dx + 9.0f);
                ComPtr<ID2D1Factory> fac;
                ctx.dc->GetFactory(&fac);
                ComPtr<ID2D1PathGeometry> geo;
                if (fac && SUCCEEDED(fac->CreatePathGeometry(&geo))) {
                    ComPtr<ID2D1GeometrySink> sink;
                    if (SUCCEEDED(geo->Open(&sink))) {
                        sink->BeginFigure(D2D1::Point2F(vx, topY), D2D1_FIGURE_BEGIN_HOLLOW);
                        sink->AddQuadraticBezier(
                            D2D1::QuadraticBezierSegment(D2D1::Point2F(ctrlX, midY), D2D1::Point2F(vx, botY)));
                        sink->EndFigure(D2D1_FIGURE_END_OPEN);
                        sink->Close();
                        ctx.dc->DrawGeometry(geo.Get(), ctx.brush, 1.4f);
                    }
                }
            } else if (d == L'{' || d == L'}') {
                float vx = dx + 5.0f;
                ctx.dc->DrawLine(D2D1::Point2F(vx, topY), D2D1::Point2F(vx, botY), ctx.brush, 1.4f);
            }
        };
        if (b.delimLeft) drawDelim(b.delimLeft, x, true);
        DrawMathBox(ctx, inner, x + padL, baselineY);
        if (b.delimRight) drawDelim(b.delimRight, x + padL + inner.w, false);
        break;
    }
    case MathBox::Kind::Grid: {
        float colGap = b.gridIsAligned ? 4.0f : 14.0f;
        float rowGap = 6.0f;
        float curY = baselineY - b.asc;
        for (int r = 0; r < b.gridRows; ++r) {
            float rowBaseY = curY + b.rowAsc[r];
            float curX = x;
            for (int c = 0; c < b.gridCols; ++c) {
                const auto& cell = b.children[r * b.gridCols + c];
                float cellX = curX;
                if (b.gridIsAligned) {
                    if (c % 2 == 0) cellX = curX + (b.colWidths[c] - cell.w); // right-align before &
                } else {
                    cellX = curX + (b.colWidths[c] - cell.w) * 0.5f; // center matrix cells
                }
                DrawMathBox(ctx, cell, cellX, rowBaseY);
                curX += b.colWidths[c] + colGap;
            }
            curY += b.rowAsc[r] + b.rowDesc[r] + rowGap;
        }
        break;
    }
    }
}

} // namespace ShellThumbsMath

static void MeasureInlineMath(MarkdownPreviewData* data, const std::wstring& tex, int& outW, int& outH) {
    if (!data || !data->dwriteFactory) {
        outW = (int)(tex.size() * 8 + 8);
        outH = 24;
        return;
    }
    ShellThumbsMath::MathCtx ctx{data->dwriteFactory.Get(), nullptr, nullptr};
    ShellThumbsMath::LatexParser p(tex, ctx);
    auto box = p.ParseSequence(15.5f, false);
    outW = (int)std::ceil(box.w) + 6;
    outH = (std::max)(22, (int)std::ceil(box.h()) + 4);
}

static void RenderInlineMath(MarkdownPreviewData* data, const std::wstring& tex, int x, int baselineY) {
    if (!data || !data->dcTarget || !data->dwriteFactory) return;
    ComPtr<ID2D1SolidColorBrush> br;
    data->dcTarget->CreateSolidColorBrush(data->theme.textPrimaryD2D, &br);
    ShellThumbsMath::MathCtx ctx{data->dwriteFactory.Get(), data->dcTarget.Get(), br.Get()};
    ShellThumbsMath::LatexParser p(tex, ctx);
    auto box = p.ParseSequence(15.5f, false);
    ShellThumbsMath::DrawMathBox(ctx, box, (float)x + 3.0f, (float)baselineY);
}

static void LayoutMathBlock(MarkdownPreviewData* data, BlockNode& block, int /*bMaxW*/) {
    if (!data || !data->dwriteFactory) {
        block.height = 60;
        return;
    }
    ShellThumbsMath::MathCtx ctx{data->dwriteFactory.Get(), nullptr, nullptr};
    ShellThumbsMath::LatexParser p(block.mathSource, ctx);
    auto box = p.ParseSequence(18.0f, true);
    int contentH = (std::max)(32, (int)std::ceil(box.h()));
    block.height = contentH + 28 + 14; // card padding + bottom margin
}

static void RenderMathBlock(MarkdownPreviewData* data, const BlockNode& block, int drawY, int bPadX, int bMaxW) {
    if (!data || !data->dcTarget || !data->dwriteFactory) return;
    ComPtr<ID2D1SolidColorBrush> brText, brBg, brBorder;
    data->dcTarget->CreateSolidColorBrush(data->theme.textPrimaryD2D, &brText);
    data->dcTarget->CreateSolidColorBrush(data->theme.codeBgD2D, &brBg);
    data->dcTarget->CreateSolidColorBrush(data->theme.borderD2D, &brBorder);

    ShellThumbsMath::MathCtx ctx{data->dwriteFactory.Get(), data->dcTarget.Get(), brText.Get()};
    ShellThumbsMath::LatexParser p(block.mathSource, ctx);
    auto box = p.ParseSequence(18.0f, true);

    int cardH = (std::max)(32, (int)std::ceil(box.h())) + 28;
    D2D1_ROUNDED_RECT rr{D2D1::RectF((float)bPadX + 0.5f, (float)drawY + 0.5f, (float)(bPadX + bMaxW) - 0.5f,
                                     (float)(drawY + cardH) - 0.5f),
                         6.0f, 6.0f};
    data->dcTarget->FillRoundedRectangle(&rr, brBg.Get());
    data->dcTarget->DrawRoundedRectangle(&rr, brBorder.Get(), 1.0f);

    float availW = (float)(bMaxW - 32);
    float scale = (box.w > availW && box.w > 0.0f) ? (availW / box.w) : 1.0f;
    float drawW = box.w * scale;
    float startX = (float)bPadX + ((float)bMaxW - drawW) * 0.5f;
    float centerY = (float)drawY + (float)cardH * 0.5f;
    float baselineY = centerY + (box.asc - box.desc) * 0.5f * scale;

    if (scale < 1.0f) {
        D2D1_MATRIX_3X2_F prev;
        data->dcTarget->GetTransform(&prev);
        data->dcTarget->SetTransform(D2D1::Matrix3x2F::Scale(scale, scale, D2D1::Point2F(startX, baselineY)) * prev);
        ShellThumbsMath::DrawMathBox(ctx, box, startX, baselineY);
        data->dcTarget->SetTransform(&prev);
    } else {
        ShellThumbsMath::DrawMathBox(ctx, box, startX, baselineY);
    }
}
