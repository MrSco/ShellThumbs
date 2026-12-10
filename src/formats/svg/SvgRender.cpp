// SPDX-License-Identifier: MIT
// SvgRender.cpp: ShellThumbs thumbnail and preview renderer for svg formats.
#include "SvgRender.h"
#include <d2d1_3.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>
#include <vector>
#include <algorithm>
#include <cstring>
#include <shlwapi.h>

#include <dwrite.h>
#include <dwrite_1.h>
#include <wincodec.h>
#include <wincrypt.h>
#include <regex>
#include <string>
#include <sstream>
#include <map>
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "crypt32.lib")
#pragma comment(lib, "windowscodecs.lib")

using Microsoft::WRL::ComPtr;

#include <mutex>

static float ParseSvgFloat(const std::string& str, float defaultVal) {
    if (str.empty()) return defaultVal;
    try {
        size_t idx = 0;
        return std::stof(str, &idx);
    } catch (...) {
        return defaultVal;
    }
}

static std::string ExtractAttr(const std::string& attrs, const std::string& name) {
    std::regex re("\\b" + name + "\\s*=\\s*([\"'])(.*?)\\1", std::regex::icase);
    std::smatch m;
    if (std::regex_search(attrs, m, re)) {
        return m[2].str();
    }
    return "";
}

// Convert fill="rgba(r,g,b,a)" to fill="#RRGGBB" fill-opacity="a" for Direct2D SVG compatibility
// Direct2D SVG Document API does NOT support rgb(...) syntax and defaults to black (#000000).
static std::string SanitizeRgba(const std::string& input) {
    if (input.find("rgba") == std::string::npos && input.find("RGBA") == std::string::npos) {
        return input;
    }

    auto replaceRgbaAttr = [](const std::string& str, const std::string& attrName) -> std::string {
        std::regex re(
            "\\b" + attrName +
                "\\s*=\\s*([\"'])rgba\\s*\\(\\s*(\\d+)\\s*,\\s*(\\d+)\\s*,\\s*(\\d+)\\s*,\\s*([\\d\\.]+)\\s*\\)\\1",
            std::regex::icase);
        std::string res;
        res.reserve(str.size());
        auto it = std::sregex_iterator(str.begin(), str.end(), re);
        auto end = std::sregex_iterator();
        size_t lastPos = 0;
        for (; it != end; ++it) {
            const auto& m = *it;
            res.append(str, lastPos, m.position() - lastPos);
            int r = (std::clamp)(std::stoi(m[2].str()), 0, 255);
            int g = (std::clamp)(std::stoi(m[3].str()), 0, 255);
            int b = (std::clamp)(std::stoi(m[4].str()), 0, 255);
            std::string a = m[5].str();
            char hexBuf[16];
            snprintf(hexBuf, sizeof(hexBuf), "#%02x%02x%02x", r, g, b);

            res += attrName + "=\"" + hexBuf + "\" " + attrName + "-opacity=\"" + a + "\"";
            lastPos = m.position() + m.length();
        }
        res.append(str, lastPos, std::string::npos);
        return res;
    };

    auto replaceRgbaStyle = [](const std::string& str, const std::string& propName) -> std::string {
        std::regex re("\\b" + propName +
                          "\\s*:\\s*rgba\\s*\\(\\s*(\\d+)\\s*,\\s*(\\d+)\\s*,\\s*(\\d+)\\s*,\\s*([\\d\\.]+)\\s*\\)",
                      std::regex::icase);
        std::string res;
        res.reserve(str.size());
        auto it = std::sregex_iterator(str.begin(), str.end(), re);
        auto end = std::sregex_iterator();
        size_t lastPos = 0;
        for (; it != end; ++it) {
            const auto& m = *it;
            res.append(str, lastPos, m.position() - lastPos);
            int r = (std::clamp)(std::stoi(m[1].str()), 0, 255);
            int g = (std::clamp)(std::stoi(m[2].str()), 0, 255);
            int b = (std::clamp)(std::stoi(m[3].str()), 0, 255);
            std::string a = m[4].str();
            char hexBuf[16];
            snprintf(hexBuf, sizeof(hexBuf), "#%02x%02x%02x", r, g, b);

            res += propName + ": " + hexBuf + "; " + propName + "-opacity: " + a;
            lastPos = m.position() + m.length();
        }
        res.append(str, lastPos, std::string::npos);
        return res;
    };

    std::string result = replaceRgbaAttr(input, "fill");
    result = replaceRgbaAttr(result, "stroke");
    result = replaceRgbaStyle(result, "fill");
    result = replaceRgbaStyle(result, "stroke");

    // Strip unsupported filter="url(...)" attributes that break Direct2D SVG transform cascades
    {
        std::regex reFilter(R"(filter\s*=\s*(["'])url\s*\([^)]*\)\1)", std::regex::icase);
        result = std::regex_replace(result, reFilter, "");
    }

    return result;
}

// Inline <style> .className { fill:...; stroke:...; ... } rules onto SVG elements for Direct2D compatibility
static std::string InlineSvgCssClasses(const std::string& svgXml) {
    if (svgXml.find("<style") == std::string::npos && svgXml.find("<STYLE") == std::string::npos) {
        return svgXml;
    }

    std::map<std::string, std::map<std::string, std::string>> cssClasses;
    {
        std::regex styleRe(R"(<style\b[^>]*>([\s\S]*?)</style>)", std::regex::icase);
        auto sIt = std::sregex_iterator(svgXml.begin(), svgXml.end(), styleRe);
        auto sEnd = std::sregex_iterator();
        for (; sIt != sEnd; ++sIt) {
            std::string cssText = (*sIt)[1].str();
            std::regex ruleRe(R"(\.([a-zA-Z0-9_-]+)\s*\{([^}]*)\})");
            auto rIt = std::sregex_iterator(cssText.begin(), cssText.end(), ruleRe);
            auto rEnd = std::sregex_iterator();
            for (; rIt != rEnd; ++rIt) {
                std::string clsName = (*rIt)[1].str();
                std::string body = (*rIt)[2].str();
                std::regex declRe(R"(([a-zA-Z0-9_-]+)\s*:\s*([^;]+);?)");
                auto dIt = std::sregex_iterator(body.begin(), body.end(), declRe);
                auto dEnd = std::sregex_iterator();
                for (; dIt != dEnd; ++dIt) {
                    std::string prop = (*dIt)[1].str();
                    std::string val = (*dIt)[2].str();
                    size_t p1 = val.find_first_not_of(" \t\r\n");
                    size_t p2 = val.find_last_not_of(" \t\r\n");
                    if (p1 != std::string::npos && p2 != std::string::npos) {
                        val = val.substr(p1, p2 - p1 + 1);
                    }
                    cssClasses[clsName][prop] = val;
                }
            }
        }
    }

    if (cssClasses.empty()) return svgXml;

    static const char* const kSvgProps[] = {"fill",
                                            "fill-opacity",
                                            "fill-rule",
                                            "stroke",
                                            "stroke-width",
                                            "stroke-opacity",
                                            "stroke-linecap",
                                            "stroke-linejoin",
                                            "stroke-dasharray",
                                            "stroke-dashoffset",
                                            "stroke-miterlimit",
                                            "opacity",
                                            "stop-color",
                                            "stop-opacity",
                                            "display",
                                            "visibility"};
    auto isSupportedProp = [](const std::string& p) {
        for (const char* sp : kSvgProps) {
            if (_stricmp(p.c_str(), sp) == 0) return true;
        }
        return false;
    };

    std::string result;
    result.reserve(svgXml.size() + 512);
    size_t cursor = 0;
    while (cursor < svgXml.size()) {
        size_t tagOpen = svgXml.find('<', cursor);
        if (tagOpen == std::string::npos) {
            result.append(svgXml, cursor, std::string::npos);
            break;
        }
        result.append(svgXml, cursor, tagOpen - cursor);
        size_t tagClose = svgXml.find('>', tagOpen);
        if (tagClose == std::string::npos) {
            result.append(svgXml, tagOpen, std::string::npos);
            break;
        }

        std::string tagContent = svgXml.substr(tagOpen + 1, tagClose - tagOpen - 1);
        cursor = tagClose + 1;

        if (!tagContent.empty() && tagContent[0] != '/' && tagContent[0] != '!' && tagContent[0] != '?') {
            std::string clsAttr = ExtractAttr(tagContent, "class");
            if (!clsAttr.empty()) {
                std::string injected;
                std::istringstream iss(clsAttr);
                std::string clsToken;
                while (iss >> clsToken) {
                    auto it = cssClasses.find(clsToken);
                    if (it != cssClasses.end()) {
                        for (const auto& [prop, val] : it->second) {
                            if (isSupportedProp(prop) && ExtractAttr(tagContent, prop).empty()) {
                                injected += " " + prop + "=\"" + val + "\"";
                            }
                        }
                    }
                }
                if (!injected.empty()) {
                    bool selfClosing = (!tagContent.empty() && tagContent.back() == '/');
                    if (selfClosing) {
                        tagContent.insert(tagContent.size() - 1, injected);
                    } else {
                        tagContent += injected;
                    }
                }
            }
        }
        result.push_back('<');
        result.append(tagContent);
        result.push_back('>');
    }
    return result;
}

class SvgPathSink : public ID2D1SimplifiedGeometrySink {
  public:
    std::string pathData;
    float offsetX = 0.0f;
    float offsetY = 0.0f;

    STDMETHOD_(void, BeginFigure)(D2D1_POINT_2F startPoint, D2D1_FIGURE_BEGIN) override {
        char buf[64];
        snprintf(buf, sizeof(buf), "M%.2f,%.2f ", startPoint.x + offsetX, startPoint.y + offsetY);
        pathData += buf;
    }
    STDMETHOD_(void, AddLines)(const D2D1_POINT_2F* points, UINT32 pointsCount) override {
        char buf[64];
        for (UINT32 i = 0; i < pointsCount; ++i) {
            snprintf(buf, sizeof(buf), "L%.2f,%.2f ", points[i].x + offsetX, points[i].y + offsetY);
            pathData += buf;
        }
    }
    STDMETHOD_(void, AddBeziers)(const D2D1_BEZIER_SEGMENT* beziers, UINT32 beziersCount) override {
        char buf[128];
        for (UINT32 i = 0; i < beziersCount; ++i) {
            snprintf(buf, sizeof(buf), "C%.2f,%.2f %.2f,%.2f %.2f,%.2f ", beziers[i].point1.x + offsetX,
                     beziers[i].point1.y + offsetY, beziers[i].point2.x + offsetX, beziers[i].point2.y + offsetY,
                     beziers[i].point3.x + offsetX, beziers[i].point3.y + offsetY);
            pathData += buf;
        }
    }
    STDMETHOD_(void, EndFigure)(D2D1_FIGURE_END figureEnd) override {
        if (figureEnd == D2D1_FIGURE_END_CLOSED) {
            pathData += "Z ";
        }
    }
    STDMETHOD(Close)() override { return S_OK; }
    STDMETHOD_(void, SetFillMode)(D2D1_FILL_MODE) override {}
    STDMETHOD_(void, SetSegmentFlags)(D2D1_PATH_SEGMENT) override {}
    STDMETHOD(QueryInterface)(REFIID riid, void** ppv) override {
        if (riid == __uuidof(IUnknown) || riid == __uuidof(ID2D1SimplifiedGeometrySink)) {
            *ppv = this;
            return S_OK;
        }
        return E_NOINTERFACE;
    }
    STDMETHOD_(ULONG, AddRef)() override { return 1; }
    STDMETHOD_(ULONG, Release)() override { return 1; }
};

class CustomTextToPathRenderer : public IDWriteTextRenderer {
  public:
    std::string* pPathData = nullptr;

    STDMETHOD(DrawGlyphRun)(void* clientDrawingContext, FLOAT baselineOriginX, FLOAT baselineOriginY,
                            DWRITE_MEASURING_MODE measuringMode, const DWRITE_GLYPH_RUN* glyphRun,
                            const DWRITE_GLYPH_RUN_DESCRIPTION* glyphRunDescription,
                            IUnknown* clientDrawingEffect) override {
        (void)clientDrawingContext;
        (void)measuringMode;
        (void)glyphRunDescription;
        (void)clientDrawingEffect;
        if (!pPathData || !glyphRun || !glyphRun->fontFace) return S_OK;
        SvgPathSink sink;
        sink.offsetX = baselineOriginX;
        sink.offsetY = baselineOriginY;
        HRESULT hr = glyphRun->fontFace->GetGlyphRunOutline(
            glyphRun->fontEmSize, glyphRun->glyphIndices, glyphRun->glyphAdvances, glyphRun->glyphOffsets,
            glyphRun->glyphCount, glyphRun->isSideways, (glyphRun->bidiLevel % 2) != 0, &sink);
        if (SUCCEEDED(hr)) {
            *pPathData += sink.pathData;
        }
        return S_OK;
    }
    STDMETHOD(DrawUnderline)(void*, FLOAT, FLOAT, const DWRITE_UNDERLINE*, IUnknown*) override { return S_OK; }
    STDMETHOD(DrawStrikethrough)(void*, FLOAT, FLOAT, const DWRITE_STRIKETHROUGH*, IUnknown*) override { return S_OK; }
    STDMETHOD(DrawInlineObject)(void*, FLOAT, FLOAT, IDWriteInlineObject*, BOOL, BOOL, IUnknown*) override {
        return S_OK;
    }
    STDMETHOD(IsPixelSnappingDisabled)(void*, BOOL* isDisabled) override {
        *isDisabled = FALSE;
        return S_OK;
    }
    STDMETHOD(GetCurrentTransform)(void*, DWRITE_MATRIX* transform) override {
        transform->m11 = 1.0f;
        transform->m12 = 0.0f;
        transform->m21 = 0.0f;
        transform->m22 = 1.0f;
        transform->dx = 0.0f;
        transform->dy = 0.0f;
        return S_OK;
    }
    STDMETHOD(GetPixelsPerDip)(void*, FLOAT* pixelsPerDip) override {
        *pixelsPerDip = 1.0f;
        return S_OK;
    }
    STDMETHOD(QueryInterface)(REFIID riid, void** ppv) override {
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IDWritePixelSnapping) ||
            riid == __uuidof(IDWriteTextRenderer)) {
            *ppv = this;
            return S_OK;
        }
        return E_NOINTERFACE;
    }
    STDMETHOD_(ULONG, AddRef)() override { return 1; }
    STDMETHOD_(ULONG, Release)() override { return 1; }
};

struct SvgGroupContext {
    std::string fontFamily;
    float fontSize = 0.0f;
    std::string fontWeight;
    std::string fill;
    float fillOpacity = 1.0f;
    std::string textAnchor;
    std::string className;
};

// Converts all <text> elements in the SVG into native <path> elements so Direct2D renders everything in exact painter's
// order
static std::string ConvertSvgTextToPaths(const std::string& svgXml, IDWriteFactory* dwriteFactory) {
    if (svgXml.find("<text") == std::string::npos || !dwriteFactory) {
        return svgXml;
    }

    float svgViewportW = 800.0f;
    float svgViewportH = 600.0f;
    {
        size_t sStart = svgXml.find("<svg");
        if (sStart != std::string::npos) {
            size_t sEnd = svgXml.find('>', sStart);
            if (sEnd != std::string::npos) {
                std::string svgAttrs = svgXml.substr(sStart + 4, sEnd - sStart - 4);
                std::string vbStr = ExtractAttr(svgAttrs, "viewBox");
                if (!vbStr.empty()) {
                    float vx = 0, vy = 0, vw = 0, vh = 0;
                    if (sscanf_s(vbStr.c_str(), "%f %f %f %f", &vx, &vy, &vw, &vh) == 4 ||
                        sscanf_s(vbStr.c_str(), "%f,%f,%f,%f", &vx, &vy, &vw, &vh) == 4) {
                        if (vw > 0 && vh > 0) {
                            svgViewportW = vw;
                            svgViewportH = vh;
                        }
                    }
                } else {
                    float wVal = ParseSvgFloat(ExtractAttr(svgAttrs, "width"), 0.0f);
                    float hVal = ParseSvgFloat(ExtractAttr(svgAttrs, "height"), 0.0f);
                    if (wVal > 0) svgViewportW = wVal;
                    if (hVal > 0) svgViewportH = hVal;
                }
            }
        }
    }

    // Parse CSS classes
    std::map<std::string, std::map<std::string, std::string>> cssClasses;
    {
        std::regex styleRe(R"(<style\b[^>]*>([\s\S]*?)</style>)", std::regex::icase);
        std::smatch sm;
        if (std::regex_search(svgXml, sm, styleRe)) {
            std::string cssText = sm[1].str();
            std::regex ruleRe(R"(\.([a-zA-Z0-9_-]+)\s*\{([^}]*)\})");
            auto rIt = std::sregex_iterator(cssText.begin(), cssText.end(), ruleRe);
            auto rEnd = std::sregex_iterator();
            for (; rIt != rEnd; ++rIt) {
                std::string clsName = (*rIt)[1].str();
                std::string body = (*rIt)[2].str();
                std::regex declRe(R"(([a-zA-Z0-9_-]+)\s*:\s*([^;]+);?)");
                auto dIt = std::sregex_iterator(body.begin(), body.end(), declRe);
                auto dEnd = std::sregex_iterator();
                for (; dIt != dEnd; ++dIt) {
                    std::string prop = (*dIt)[1].str();
                    std::string val = (*dIt)[2].str();
                    size_t p1 = val.find_first_not_of(" \t\r\n");
                    size_t p2 = val.find_last_not_of(" \t\r\n");
                    if (p1 != std::string::npos && p2 != std::string::npos) {
                        val = val.substr(p1, p2 - p1 + 1);
                    }
                    cssClasses[clsName][prop] = val;
                }
            }
        }
    }

    std::string result;
    result.reserve(svgXml.size() * 2);

    std::vector<SvgGroupContext> groupStack;
    SvgGroupContext rootCtx;
    groupStack.push_back(rootCtx);

    size_t cursor = 0;
    while (cursor < svgXml.size()) {
        size_t tagOpen = svgXml.find('<', cursor);
        if (tagOpen == std::string::npos) {
            result.append(svgXml, cursor, std::string::npos);
            break;
        }

        // Copy everything before tag
        result.append(svgXml, cursor, tagOpen - cursor);

        size_t tagClose = svgXml.find('>', tagOpen);
        if (tagClose == std::string::npos) {
            result.append(svgXml, tagOpen, std::string::npos);
            break;
        }

        std::string tagContent = svgXml.substr(tagOpen + 1, tagClose - tagOpen - 1);
        cursor = tagClose + 1;

        if (tagContent.empty()) continue;

        // Closing tag
        if (tagContent[0] == '/') {
            std::string tagName = tagContent.substr(1);
            size_t sp = tagName.find_first_of(" \t\r\n");
            if (sp != std::string::npos) tagName = tagName.substr(0, sp);
            if (_stricmp(tagName.c_str(), "g") == 0 && groupStack.size() > 1) {
                groupStack.pop_back();
            }
            result += "<" + tagContent + ">";
            continue;
        }

        size_t sp = tagContent.find_first_of(" \t\r\n");
        std::string tagName = (sp == std::string::npos) ? tagContent : tagContent.substr(0, sp);
        std::string tagAttrs = (sp == std::string::npos) ? "" : tagContent.substr(sp + 1);
        bool isSelfClosing = (!tagAttrs.empty() && tagAttrs.back() == '/');

        if (_stricmp(tagName.c_str(), "g") == 0) {
            SvgGroupContext newCtx = groupStack.back();
            std::string cls = ExtractAttr(tagAttrs, "class");
            if (!cls.empty()) {
                newCtx.className = cls;
                if (cssClasses.count(cls)) {
                    if (cssClasses[cls].count("font-family")) newCtx.fontFamily = cssClasses[cls]["font-family"];
                    if (cssClasses[cls].count("font-size"))
                        newCtx.fontSize = ParseSvgFloat(cssClasses[cls]["font-size"], newCtx.fontSize);
                    if (cssClasses[cls].count("font-weight")) newCtx.fontWeight = cssClasses[cls]["font-weight"];
                    if (cssClasses[cls].count("fill")) newCtx.fill = cssClasses[cls]["fill"];
                }
            }
            std::string fFam = ExtractAttr(tagAttrs, "font-family");
            if (!fFam.empty()) newCtx.fontFamily = fFam;
            std::string fSize = ExtractAttr(tagAttrs, "font-size");
            if (!fSize.empty()) newCtx.fontSize = ParseSvgFloat(fSize, newCtx.fontSize);
            std::string fWeight = ExtractAttr(tagAttrs, "font-weight");
            if (!fWeight.empty()) newCtx.fontWeight = fWeight;
            std::string fill = ExtractAttr(tagAttrs, "fill");
            if (!fill.empty()) newCtx.fill = fill;
            std::string fillOp = ExtractAttr(tagAttrs, "fill-opacity");
            if (!fillOp.empty()) newCtx.fillOpacity = ParseSvgFloat(fillOp, newCtx.fillOpacity);
            std::string anchor = ExtractAttr(tagAttrs, "text-anchor");
            if (!anchor.empty()) newCtx.textAnchor = anchor;

            if (!isSelfClosing) {
                groupStack.push_back(newCtx);
            }
            result += "<" + tagContent + ">";
        } else if (_stricmp(tagName.c_str(), "text") == 0) {
            size_t textEnd = svgXml.find("</text>", cursor);
            std::string innerText = "";
            if (textEnd != std::string::npos) {
                innerText = svgXml.substr(cursor, textEnd - cursor);
                cursor = textEnd + 7;
            }

            // Strip nested XML tags like <tspan>
            std::regex stripTags("<[^>]+>");
            innerText = std::regex_replace(innerText, stripTags, "");

            // Decode HTML entities
            auto replaceAll = [](std::string& s, const std::string& from, const std::string& to) {
                size_t pos = 0;
                while ((pos = s.find(from, pos)) != std::string::npos) {
                    s.replace(pos, from.length(), to);
                    pos += to.length();
                }
            };
            replaceAll(innerText, "&amp;", "&");
            replaceAll(innerText, "&lt;", "<");
            replaceAll(innerText, "&gt;", ">");
            replaceAll(innerText, "&quot;", "\"");
            replaceAll(innerText, "&apos;", "'");

            size_t first = innerText.find_first_not_of(" \t\r\n");
            size_t last = innerText.find_last_not_of(" \t\r\n");
            if (first != std::string::npos && last != std::string::npos) {
                innerText = innerText.substr(first, (last - first + 1));
            } else {
                innerText.clear();
            }

            if (innerText.empty()) continue;

            const SvgGroupContext& curCtx = groupStack.back();

            std::string xStr = ExtractAttr(tagAttrs, "x");
            std::string yStr = ExtractAttr(tagAttrs, "y");
            std::string dxStr = ExtractAttr(tagAttrs, "dx");
            std::string dyStr = ExtractAttr(tagAttrs, "dy");

            std::string cls = ExtractAttr(tagAttrs, "class");
            std::string clsFontFamily, clsFontWeight, clsFill;
            float clsFontSize = 0.0f;
            if (!cls.empty() && cssClasses.count(cls)) {
                if (cssClasses[cls].count("font-family")) clsFontFamily = cssClasses[cls]["font-family"];
                if (cssClasses[cls].count("font-size")) clsFontSize = ParseSvgFloat(cssClasses[cls]["font-size"], 0.0f);
                if (cssClasses[cls].count("font-weight")) clsFontWeight = cssClasses[cls]["font-weight"];
                if (cssClasses[cls].count("fill")) clsFill = cssClasses[cls]["fill"];
            }

            std::string styleAttr = ExtractAttr(tagAttrs, "style");
            auto extractStyleProp = [&](const char* prop) -> std::string {
                if (styleAttr.empty()) return "";
                std::string key = std::string(prop) + ":";
                size_t p = styleAttr.find(key);
                if (p == std::string::npos) return "";
                size_t v1 = styleAttr.find_first_not_of(" \t", p + key.size());
                if (v1 == std::string::npos) return "";
                size_t v2 = styleAttr.find(';', v1);
                std::string val = (v2 != std::string::npos) ? styleAttr.substr(v1, v2 - v1) : styleAttr.substr(v1);
                while (!val.empty() && (val.back() == ' ' || val.back() == '\t'))
                    val.pop_back();
                return val;
            };

            float fontSize = ParseSvgFloat(extractStyleProp("font-size"), 0.0f);
            if (fontSize <= 0.0f) fontSize = ParseSvgFloat(ExtractAttr(tagAttrs, "font-size"), 0.0f);
            if (fontSize <= 0.0f) fontSize = clsFontSize;
            if (fontSize <= 0.0f) fontSize = curCtx.fontSize;
            if (fontSize <= 0.0f) fontSize = 12.0f;

            auto resolveCoord = [&](const std::string& s, float pctBase) -> float {
                if (s.empty()) return 0.0f;
                float val = ParseSvgFloat(s, 0.0f);
                if (s.find('%') != std::string::npos) return val * 0.01f * pctBase;
                if (s.find("em") != std::string::npos) return val * fontSize;
                return val;
            };
            float x = resolveCoord(xStr, svgViewportW) + resolveCoord(dxStr, svgViewportW);
            float y = resolveCoord(yStr, svgViewportH) + resolveCoord(dyStr, svgViewportH);

            std::string fontFamily = extractStyleProp("font-family");
            if (fontFamily.empty()) fontFamily = ExtractAttr(tagAttrs, "font-family");
            if (fontFamily.empty()) fontFamily = clsFontFamily;
            if (fontFamily.empty()) fontFamily = curCtx.fontFamily;
            if (fontFamily.empty()) fontFamily = "Segoe UI";

            {
                size_t c = fontFamily.find(',');
                if (c != std::string::npos) fontFamily = fontFamily.substr(0, c);
                size_t q = fontFamily.find_first_of("\"'");
                while (q != std::string::npos) {
                    fontFamily.erase(q, 1);
                    q = fontFamily.find_first_of("\"'");
                }
                size_t p1 = fontFamily.find_first_not_of(" \t\r\n");
                size_t p2 = fontFamily.find_last_not_of(" \t\r\n");
                if (p1 != std::string::npos && p2 != std::string::npos) {
                    fontFamily = fontFamily.substr(p1, p2 - p1 + 1);
                }
            }
            if (_stricmp(fontFamily.c_str(), "sans-serif") == 0) fontFamily = "Segoe UI";
            if (_stricmp(fontFamily.c_str(), "monospace") == 0) fontFamily = "Consolas";

            int flen = MultiByteToWideChar(CP_UTF8, 0, fontFamily.c_str(), (int)fontFamily.length(), nullptr, 0);
            std::wstring wFamily(flen, 0);
            MultiByteToWideChar(CP_UTF8, 0, fontFamily.c_str(), (int)fontFamily.length(), &wFamily[0], flen);

            std::string fontWeightStr = ExtractAttr(tagAttrs, "font-weight");
            if (fontWeightStr.empty()) fontWeightStr = clsFontWeight;
            if (fontWeightStr.empty()) fontWeightStr = curCtx.fontWeight;
            DWRITE_FONT_WEIGHT weight = DWRITE_FONT_WEIGHT_NORMAL;
            if (!fontWeightStr.empty()) {
                float wNum = ParseSvgFloat(fontWeightStr, 0.0f);
                if (wNum >= 100.0f && wNum <= 950.0f) {
                    weight = (DWRITE_FONT_WEIGHT)(int)wNum;
                } else if (_stricmp(fontWeightStr.c_str(), "bold") == 0) {
                    weight = DWRITE_FONT_WEIGHT_BOLD;
                } else if (_stricmp(fontWeightStr.c_str(), "bolder") == 0) {
                    weight = DWRITE_FONT_WEIGHT_EXTRA_BOLD;
                }
            }

            std::string anchor = ExtractAttr(tagAttrs, "text-anchor");
            if (anchor.empty()) anchor = curCtx.textAnchor;
            if (anchor.empty()) anchor = "start";

            std::string fillStr = extractStyleProp("fill");
            if (fillStr.empty()) fillStr = ExtractAttr(tagAttrs, "fill");
            if (fillStr.empty() || _stricmp(fillStr.c_str(), "currentColor") == 0) fillStr = clsFill;
            if (fillStr.empty() || _stricmp(fillStr.c_str(), "currentColor") == 0) fillStr = curCtx.fill;
            if (fillStr.empty() || _stricmp(fillStr.c_str(), "currentColor") == 0) fillStr = "#000000";

            float opacity = ParseSvgFloat(ExtractAttr(tagAttrs, "fill-opacity"), 1.0f);
            if (opacity >= 1.0f) opacity = curCtx.fillOpacity;

            std::string strokeStr = ExtractAttr(tagAttrs, "stroke");
            std::string strokeWidthStr = ExtractAttr(tagAttrs, "stroke-width");
            std::string letterSpacingStr = ExtractAttr(tagAttrs, "letter-spacing");
            if (letterSpacingStr.empty() && !cls.empty() && cssClasses.count(cls) &&
                cssClasses[cls].count("letter-spacing")) {
                letterSpacingStr = cssClasses[cls]["letter-spacing"];
            }

            std::string transformAttr = ExtractAttr(tagAttrs, "transform");

            int wlen = MultiByteToWideChar(CP_UTF8, 0, innerText.c_str(), (int)innerText.length(), nullptr, 0);
            std::wstring wText(wlen, 0);
            MultiByteToWideChar(CP_UTF8, 0, innerText.c_str(), (int)innerText.length(), &wText[0], wlen);

            ComPtr<IDWriteTextFormat> textFormat;
            HRESULT hr = dwriteFactory->CreateTextFormat(wFamily.c_str(), nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
                                                         DWRITE_FONT_STRETCH_NORMAL, fontSize, L"en-us", &textFormat);
            if (FAILED(hr)) {
                dwriteFactory->CreateTextFormat(L"Segoe UI", nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
                                                DWRITE_FONT_STRETCH_NORMAL, fontSize, L"en-us", &textFormat);
            }

            std::string generatedPathData;
            if (textFormat) {
                ComPtr<IDWriteTextLayout> textLayout;
                if (SUCCEEDED(dwriteFactory->CreateTextLayout(wText.c_str(), (UINT32)wText.length(), textFormat.Get(),
                                                              10000.0f, 10000.0f, &textLayout))) {

                    // Support letter-spacing if specified (e.g. "0.14em", "-0.035em", "2px")
                    if (!letterSpacingStr.empty()) {
                        float spacing = 0.0f;
                        if (letterSpacingStr.find("em") != std::string::npos) {
                            spacing = ParseSvgFloat(letterSpacingStr, 0.0f) * fontSize;
                        } else {
                            spacing = ParseSvgFloat(letterSpacingStr, 0.0f);
                        }
                        if (spacing != 0.0f) {
                            ComPtr<IDWriteTextLayout1> textLayout1;
                            if (SUCCEEDED(textLayout.As(&textLayout1))) {
                                textLayout1->SetCharacterSpacing(0.0f, spacing, 0.0f,
                                                                 DWRITE_TEXT_RANGE{0, (UINT32)wText.length()});
                            }
                        }
                    }

                    DWRITE_TEXT_METRICS tm{};
                    textLayout->GetMetrics(&tm);

                    float left = x;
                    if (_stricmp(anchor.c_str(), "middle") == 0) {
                        left = x - tm.widthIncludingTrailingWhitespace * 0.5f;
                    } else if (_stricmp(anchor.c_str(), "end") == 0) {
                        left = x - tm.widthIncludingTrailingWhitespace;
                    }

                    DWRITE_LINE_METRICS lm{};
                    UINT32 lmCount = 0;
                    textLayout->GetLineMetrics(&lm, 1, &lmCount);
                    float baseline = (lmCount > 0) ? lm.baseline : tm.height * 0.8f;
                    float top = y - baseline;

                    CustomTextToPathRenderer renderer;
                    renderer.pPathData = &generatedPathData;
                    textLayout->Draw(nullptr, &renderer, left, top);
                }
            }

            if (!generatedPathData.empty()) {
                result += "<path d=\"" + generatedPathData + "\" fill=\"" + fillStr + "\"";
                if (opacity < 1.0f) {
                    char opBuf[32];
                    snprintf(opBuf, sizeof(opBuf), " fill-opacity=\"%.2f\"", opacity);
                    result += opBuf;
                }
                if (!strokeStr.empty()) {
                    result += " stroke=\"" + strokeStr + "\"";
                    if (!strokeWidthStr.empty()) {
                        result += " stroke-width=\"" + strokeWidthStr + "\"";
                    }
                }
                if (!transformAttr.empty()) {
                    result += " transform=\"" + transformAttr + "\"";
                }
                result += " />";
            }
        } else {
            result += "<" + tagContent + ">";
        }
    }
    return result;
}

struct SvgEmbeddedImage {
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;
    bool circularClip = false;
    std::string base64;
};

static std::vector<SvgEmbeddedImage> ExtractSvgEmbeddedImages(const std::string& svgXml) {
    std::vector<SvgEmbeddedImage> out;
    if (svgXml.find("<image") == std::string::npos && svgXml.find("<IMAGE") == std::string::npos) {
        return out;
    }

    auto parseTranslate = [](const std::string& t, float& tx, float& ty) {
        size_t p = t.find("translate(");
        if (p == std::string::npos) return;
        float a = 0.0f, b = 0.0f;
        int n = sscanf_s(t.c_str() + p + 10, "%f%*[, ]%f", &a, &b);
        if (n >= 1) tx += a;
        if (n >= 2) ty += b;
    };

    std::vector<std::pair<float, float>> gStack = {{0.0f, 0.0f}};
    size_t pos = 0;
    while (pos < svgXml.size()) {
        size_t lt = svgXml.find('<', pos);
        if (lt == std::string::npos) break;
        size_t gt = svgXml.find('>', lt + 1);
        if (gt == std::string::npos) break;
        std::string tag = svgXml.substr(lt + 1, gt - lt - 1);
        pos = gt + 1;
        if (tag.empty() || tag[0] == '!' || tag[0] == '?') continue;

        if (tag[0] == '/') {
            if (_strnicmp(tag.c_str() + 1, "g", 1) == 0 && (tag.size() == 2 || isspace((unsigned char)tag[2]))) {
                if (gStack.size() > 1) gStack.pop_back();
            }
            continue;
        }

        size_t sp = tag.find_first_of(" \t\r\n");
        std::string name = (sp == std::string::npos) ? tag : tag.substr(0, sp);
        std::string attrs = (sp == std::string::npos) ? "" : tag.substr(sp + 1);
        bool selfClosing = (!attrs.empty() && attrs.back() == '/');

        if (_stricmp(name.c_str(), "g") == 0) {
            auto cur = gStack.back();
            parseTranslate(ExtractAttr(attrs, "transform"), cur.first, cur.second);
            if (!selfClosing) gStack.push_back(cur);
        } else if (_stricmp(name.c_str(), "image") == 0) {
            std::string href = ExtractAttr(attrs, "href");
            if (href.empty()) href = ExtractAttr(attrs, "xlink:href");
            size_t b64 = href.find("base64,");
            if (b64 != std::string::npos) {
                SvgEmbeddedImage img;
                float tx = gStack.back().first;
                float ty = gStack.back().second;
                parseTranslate(ExtractAttr(attrs, "transform"), tx, ty);
                img.x = ParseSvgFloat(ExtractAttr(attrs, "x"), 0.0f) + tx;
                img.y = ParseSvgFloat(ExtractAttr(attrs, "y"), 0.0f) + ty;
                img.w = ParseSvgFloat(ExtractAttr(attrs, "width"), 0.0f);
                img.h = ParseSvgFloat(ExtractAttr(attrs, "height"), 0.0f);
                std::string clipAttr = ExtractAttr(attrs, "clip-path");
                img.circularClip = (clipAttr.find("circle") != std::string::npos);
                img.base64 = href.substr(b64 + 7);
                if (img.w > 0.0f && img.h > 0.0f && !img.base64.empty()) {
                    out.push_back(std::move(img));
                }
            }
        }
    }
    return out;
}

class D2DRenderPipeline {
  public:
    static D2DRenderPipeline& Instance() {
        static D2DRenderPipeline s_instance;
        return s_instance;
    }

    HRESULT Render(IStream* stream, UINT width, UINT height, std::vector<BYTE>& pixels, bool transparentBg = false) {
        if (!stream || !width || !height || width > 4096 || height > 4096) return E_INVALIDARG;

        std::lock_guard<std::mutex> lock(mutex_);
        if (!EnsureDevice()) return E_FAIL;

        // Ensure texture sizes
        if (!renderTexture_ || currentWidth_ != width || currentHeight_ != height) {
            D3D11_TEXTURE2D_DESC td{};
            td.Width = width;
            td.Height = height;
            td.MipLevels = 1;
            td.ArraySize = 1;
            td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            td.SampleDesc.Count = 1;
            td.Usage = D3D11_USAGE_DEFAULT;
            td.BindFlags = D3D11_BIND_RENDER_TARGET;
            HRESULT hr = d3d_->CreateTexture2D(&td, nullptr, &renderTexture_);
            if (FAILED(hr)) return hr;

            D3D11_TEXTURE2D_DESC stagingDesc = td;
            stagingDesc.Usage = D3D11_USAGE_STAGING;
            stagingDesc.BindFlags = 0;
            stagingDesc.MiscFlags = 0;
            stagingDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            hr = d3d_->CreateTexture2D(&stagingDesc, nullptr, &stagingTexture_);
            if (FAILED(hr)) return hr;

            ComPtr<IDXGISurface> surface;
            hr = renderTexture_.As(&surface);
            if (FAILED(hr)) return hr;

            hr = d2dContext_->CreateBitmapFromDxgiSurface(surface.Get(), nullptr, &renderBitmap_);
            if (FAILED(hr)) return hr;

            currentWidth_ = width;
            currentHeight_ = height;
        }

        LARGE_INTEGER zero{};
        stream->Seek(zero, STREAM_SEEK_SET, nullptr);
        HRESULT hr = S_OK;
        std::string svgXml;
        STATSTG stat{};
        if (SUCCEEDED(stream->Stat(&stat, STATFLAG_NONAME)) && stat.cbSize.QuadPart > 0 &&
            stat.cbSize.QuadPart < 20 * 1024 * 1024) {
            svgXml.resize((size_t)stat.cbSize.QuadPart);
            ULONG bytesRead = 0;
            stream->Read(&svgXml[0], (ULONG)svgXml.size(), &bytesRead);
            svgXml.resize(bytesRead);
            stream->Seek(zero, STREAM_SEEK_SET, nullptr);
        } else {
            stream->Seek(zero, STREAM_SEEK_SET, nullptr);
        }

        std::vector<SvgEmbeddedImage> embeddedImages;
        // Sanitize rgba(...) colors and convert <text> elements to native <path> elements
        if (!svgXml.empty()) {
            embeddedImages = ExtractSvgEmbeddedImages(svgXml);
            svgXml = SanitizeRgba(svgXml);
            svgXml = InlineSvgCssClasses(svgXml);
            // Honor CSS background / background-color on root <svg style="..."> by injecting a background <rect>
            size_t svgTagStart = svgXml.find("<svg");
            if (svgTagStart != std::string::npos) {
                size_t svgTagEnd = svgXml.find('>', svgTagStart);
                if (svgTagEnd != std::string::npos && svgTagEnd > svgTagStart && svgXml[svgTagEnd - 1] != '/') {
                    std::string svgOpen = svgXml.substr(svgTagStart, svgTagEnd - svgTagStart + 1);
                    size_t stylePos = svgOpen.find("style=");
                    if (stylePos != std::string::npos) {
                        size_t q1 = svgOpen.find_first_of("\"'", stylePos + 6);
                        if (q1 != std::string::npos) {
                            char q = svgOpen[q1];
                            size_t q2 = svgOpen.find(q, q1 + 1);
                            if (q2 != std::string::npos) {
                                std::string styleVal = svgOpen.substr(q1 + 1, q2 - q1 - 1);
                                size_t bgPos = styleVal.find("background-color:");
                                size_t bgOff = 17;
                                if (bgPos == std::string::npos) {
                                    bgPos = styleVal.find("background:");
                                    bgOff = 11;
                                }
                                if (bgPos != std::string::npos) {
                                    size_t vStart = styleVal.find_first_not_of(" \t", bgPos + bgOff);
                                    if (vStart != std::string::npos) {
                                        size_t vEnd = styleVal.find_first_of(";\"'", vStart);
                                        std::string bgColor = (vEnd != std::string::npos)
                                                                  ? styleVal.substr(vStart, vEnd - vStart)
                                                                  : styleVal.substr(vStart);
                                        while (!bgColor.empty() && (bgColor.back() == ' ' || bgColor.back() == '\t'))
                                            bgColor.pop_back();
                                        if (!bgColor.empty() && bgColor != "none" && bgColor != "transparent") {
                                            if (_stricmp(bgColor.c_str(), "#0d1117") == 0) {
                                                if (!transparentBg) {
                                                    svgXml.insert(
                                                        svgTagEnd + 1,
                                                        "<rect width=\"100%\" height=\"100%\" fill=\"#202020\"/>");
                                                }
                                            } else {
                                                svgXml.insert(svgTagEnd + 1,
                                                              "<rect width=\"100%\" height=\"100%\" fill=\"" + bgColor +
                                                                  "\"/>");
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
            if (dwriteFactory_) {
                svgXml = ConvertSvgTextToPaths(svgXml, dwriteFactory_.Get());
            }
        }

        ComPtr<IStream> docStream;
        if (!svgXml.empty()) {
            docStream.Attach(
                SHCreateMemStream(reinterpret_cast<const BYTE*>(svgXml.data()), static_cast<UINT>(svgXml.size())));
        }

        d2dContext_->SetTarget(renderBitmap_.Get());
        d2dContext_->BeginDraw();

        // Query user background preference from HKCU\Software\ShellThumbs\Settings
        int colorMode = 1;         // 0 = Solid Color, 1 = Adaptive (Theme) [DEFAULT], 2 = Transparent
        DWORD rgbVal = 0x00FFFFFF; // Default pure white

        HKEY hPrefKey = nullptr;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\ShellThumbs\\Settings", 0, KEY_READ, &hPrefKey) ==
            ERROR_SUCCESS) {
            DWORD dwVal = 1;
            DWORD cb = sizeof(dwVal);
            if (RegQueryValueExW(hPrefKey, L"SvgColorMode", nullptr, nullptr, reinterpret_cast<LPBYTE>(&dwVal), &cb) ==
                ERROR_SUCCESS) {
                colorMode = static_cast<int>(dwVal);
            }
            cb = sizeof(dwVal);
            if (RegQueryValueExW(hPrefKey, L"SvgColor", nullptr, nullptr, reinterpret_cast<LPBYTE>(&dwVal), &cb) ==
                ERROR_SUCCESS) {
                rgbVal = dwVal;
            }
            RegCloseKey(hPrefKey);
        }

        if (transparentBg) {
            d2dContext_->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));
        } else if (colorMode == 0) {
            // Mode 0: Solid Color (default pure white or custom RGB)
            float r = static_cast<float>((rgbVal >> 16) & 0xFF) / 255.0f;
            float g = static_cast<float>((rgbVal >> 8) & 0xFF) / 255.0f;
            float b = static_cast<float>(rgbVal & 0xFF) / 255.0f;
            d2dContext_->Clear(D2D1::ColorF(r, g, b, 1.0f));
        } else if (colorMode == 1) {
            // Mode 1: Adaptive (Theme)
            bool isDark = false;
            HKEY hThemeKey = nullptr;
            if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                              0, KEY_READ, &hThemeKey) == ERROR_SUCCESS) {
                DWORD themeVal = 1;
                DWORD cbTheme = sizeof(themeVal);
                if (RegQueryValueExW(hThemeKey, L"AppsUseLightTheme", nullptr, nullptr,
                                     reinterpret_cast<LPBYTE>(&themeVal), &cbTheme) == ERROR_SUCCESS) {
                    isDark = (themeVal == 0);
                }
                RegCloseKey(hThemeKey);
            }
            if (isDark) {
                d2dContext_->Clear(D2D1::ColorF(0.125f, 0.125f, 0.125f, 1.0f)); // #202020 studio dark canvas
            } else {
                d2dContext_->Clear(D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f)); // #FFFFFF light canvas
            }
        } else {
            // Mode 2: Transparent (theme-aware subtle checkerboard pattern)
            bool isDark = false;
            HKEY hThemeKey = nullptr;
            if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                              0, KEY_READ, &hThemeKey) == ERROR_SUCCESS) {
                DWORD themeVal = 1;
                DWORD cbTheme = sizeof(themeVal);
                if (RegQueryValueExW(hThemeKey, L"AppsUseLightTheme", nullptr, nullptr,
                                     reinterpret_cast<LPBYTE>(&themeVal), &cbTheme) == ERROR_SUCCESS) {
                    isDark = (themeVal == 0);
                }
                RegCloseKey(hThemeKey);
            }

            uint32_t p1 = isDark ? 0xFF242424 : 0xFFFFFFFF;
            uint32_t p2 = isDark ? 0xFF1B1B1B : 0xFFE2E2E2;
            uint32_t tilePixels[32 * 32];
            for (int ty = 0; ty < 32; ++ty) {
                for (int tx = 0; tx < 32; ++tx) {
                    tilePixels[ty * 32 + tx] = (((tx / 16) ^ (ty / 16)) == 0) ? p1 : p2;
                }
            }

            D2D1_BITMAP_PROPERTIES bmpProps =
                D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE));
            ComPtr<ID2D1Bitmap> patternBmp;
            bool filled = false;
            if (SUCCEEDED(d2dContext_->CreateBitmap(D2D1::SizeU(32, 32), tilePixels, 32 * sizeof(uint32_t), &bmpProps,
                                                    &patternBmp))) {
                ComPtr<ID2D1BitmapBrush> bmpBrush;
                D2D1_BITMAP_BRUSH_PROPERTIES bbp =
                    D2D1::BitmapBrushProperties(D2D1_EXTEND_MODE_WRAP, D2D1_EXTEND_MODE_WRAP);
                if (SUCCEEDED(d2dContext_->CreateBitmapBrush(patternBmp.Get(), bbp, &bmpBrush))) {
                    d2dContext_->FillRectangle(D2D1::RectF(0, 0, static_cast<float>(width), static_cast<float>(height)),
                                               bmpBrush.Get());
                    filled = true;
                }
            }
            if (!filled) {
                d2dContext_->Clear(isDark ? D2D1::ColorF(0.14f, 0.14f, 0.14f, 1.0f)
                                          : D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f));
            }
        }

        ComPtr<ID2D1SvgDocument> svg;
        IStream* activeStream = docStream ? docStream.Get() : stream;
        hr = d2dContext_->CreateSvgDocument(activeStream, D2D1::SizeF((float)width, (float)height), &svg);
        if (SUCCEEDED(hr)) {
            ComPtr<ID2D1SvgElement> root;
            svg->GetRoot(&root);

            float intrinsicW = 0.0f, intrinsicH = 0.0f;
            D2D1_SVG_VIEWBOX vb{};
            if (root && root->IsAttributeSpecified(L"viewBox") &&
                SUCCEEDED(root->GetAttributeValue(L"viewBox", D2D1_SVG_ATTRIBUTE_POD_TYPE_VIEWBOX, &vb, sizeof(vb))) &&
                vb.width > 0 && vb.height > 0) {
                intrinsicW = vb.width;
                intrinsicH = vb.height;
            } else if (root) {
                D2D1_SVG_LENGTH wLen{}, hLen{};
                if (SUCCEEDED(root->GetAttributeValue(L"width", &wLen)) && wLen.value > 0) intrinsicW = wLen.value;
                if (SUCCEEDED(root->GetAttributeValue(L"height", &hLen)) && hLen.value > 0) intrinsicH = hLen.value;
            }

            if (intrinsicW <= 0.0f || intrinsicH <= 0.0f) {
                D2D1_SIZE_F vp = svg->GetViewportSize();
                intrinsicW = vp.width > 0 ? vp.width : (float)width;
                intrinsicH = vp.height > 0 ? vp.height : (float)height;
            }

            svg->SetViewportSize(D2D1::SizeF(intrinsicW, intrinsicH));

            float scale = (std::min)((float)width / intrinsicW, (float)height / intrinsicH);
            float dx = ((float)width - intrinsicW * scale) * 0.5f;
            float dy = ((float)height - intrinsicH * scale) * 0.5f;
            d2dContext_->SetTransform(D2D1::Matrix3x2F::Scale(scale, scale) * D2D1::Matrix3x2F::Translation(dx, dy));
            d2dContext_->DrawSvgDocument(svg.Get());

            // Draw embedded <image href="data:image/...;base64,..."> elements (not supported by ID2D1SvgDocument)
            if (!embeddedImages.empty()) {
                ComPtr<IWICImagingFactory> wicFactory;
                ComPtr<ID2D1Factory> d2dFactory;
                d2dContext_->GetFactory(&d2dFactory);
                if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                               IID_PPV_ARGS(&wicFactory)))) {
                    for (const auto& img : embeddedImages) {
                        DWORD binLen = 0;
                        if (!CryptStringToBinaryA(img.base64.c_str(), static_cast<DWORD>(img.base64.size()),
                                                  CRYPT_STRING_BASE64, nullptr, &binLen, nullptr, nullptr) ||
                            binLen == 0) {
                            continue;
                        }
                        std::vector<BYTE> raw(binLen);
                        if (!CryptStringToBinaryA(img.base64.c_str(), static_cast<DWORD>(img.base64.size()),
                                                  CRYPT_STRING_BASE64, raw.data(), &binLen, nullptr, nullptr)) {
                            continue;
                        }
                        ComPtr<IStream> memStream;
                        memStream.Attach(SHCreateMemStream(raw.data(), binLen));
                        ComPtr<IWICBitmapDecoder> decoder;
                        ComPtr<IWICBitmapFrameDecode> frame;
                        ComPtr<IWICFormatConverter> conv;
                        ComPtr<ID2D1Bitmap> d2dBmp;
                        if (memStream &&
                            SUCCEEDED(wicFactory->CreateDecoderFromStream(memStream.Get(), nullptr,
                                                                          WICDecodeMetadataCacheOnDemand, &decoder)) &&
                            SUCCEEDED(decoder->GetFrame(0, &frame)) &&
                            SUCCEEDED(wicFactory->CreateFormatConverter(&conv)) &&
                            SUCCEEDED(conv->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA,
                                                       WICBitmapDitherTypeNone, nullptr, 0.0,
                                                       WICBitmapPaletteTypeCustom)) &&
                            SUCCEEDED(d2dContext_->CreateBitmapFromWicBitmap(conv.Get(), nullptr, &d2dBmp))) {
                            D2D1_RECT_F dest = D2D1::RectF(img.x, img.y, img.x + img.w, img.y + img.h);
                            if (img.circularClip && d2dFactory) {
                                ComPtr<ID2D1EllipseGeometry> ell;
                                D2D1_ELLIPSE el =
                                    D2D1::Ellipse(D2D1::Point2F(img.x + img.w * 0.5f, img.y + img.h * 0.5f),
                                                  img.w * 0.5f, img.h * 0.5f);
                                if (SUCCEEDED(d2dFactory->CreateEllipseGeometry(el, &ell))) {
                                    d2dContext_->PushLayer(D2D1::LayerParameters(dest, ell.Get()), nullptr);
                                    d2dContext_->DrawBitmap(d2dBmp.Get(), dest);
                                    d2dContext_->PopLayer();
                                    continue;
                                }
                            }
                            d2dContext_->DrawBitmap(d2dBmp.Get(), dest);
                        }
                    }
                }
            }

            d2dContext_->SetTransform(D2D1::Matrix3x2F::Identity());
        }
        HRESULT drawHr = d2dContext_->EndDraw();
        if (FAILED(hr)) return hr;
        if (FAILED(drawHr)) return drawHr;

        immediate_->CopyResource(stagingTexture_.Get(), renderTexture_.Get());

        D3D11_MAPPED_SUBRESOURCE mapped{};
        hr = immediate_->Map(stagingTexture_.Get(), 0, D3D11_MAP_READ, 0, &mapped);
        if (FAILED(hr)) return hr;

        pixels.resize((size_t)width * height * 4);
        for (UINT y = 0; y < height; ++y) {
            std::memcpy(pixels.data() + (size_t)y * width * 4,
                        static_cast<const BYTE*>(mapped.pData) + (size_t)y * mapped.RowPitch, (size_t)width * 4);
        }
        immediate_->Unmap(stagingTexture_.Get(), 0);
        stream->Seek(zero, STREAM_SEEK_SET, nullptr);
        return S_OK;
    }

  private:
    D2DRenderPipeline() : currentWidth_(0), currentHeight_(0) {}

    bool EnsureDevice() {
        if (d2dContext_) return true;

        D2D1_FACTORY_OPTIONS options{};
        HRESULT hr = D2D1CreateFactory(D2D1_FACTORY_TYPE_MULTI_THREADED, __uuidof(ID2D1Factory1), &options,
                                       reinterpret_cast<void**>(factory_.GetAddressOf()));
        if (FAILED(hr)) return false;

        UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
        D3D_FEATURE_LEVEL level{};
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, nullptr, 0, D3D11_SDK_VERSION, &d3d_,
                               &level, &immediate_);
        if (FAILED(hr)) {
            hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags, nullptr, 0, D3D11_SDK_VERSION, &d3d_,
                                   &level, &immediate_);
            if (FAILED(hr)) return false;
        }

        ComPtr<IDXGIDevice> dxgiDevice;
        if (FAILED(d3d_.As(&dxgiDevice))) return false;
        if (FAILED(factory_->CreateDevice(dxgiDevice.Get(), &d2dDevice_))) return false;

        ComPtr<ID2D1DeviceContext> baseContext;
        if (FAILED(d2dDevice_->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &baseContext))) return false;
        if (FAILED(baseContext.As(&d2dContext_))) return false;

        if (!dwriteFactory_) {
            DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                reinterpret_cast<IUnknown**>(dwriteFactory_.GetAddressOf()));
        }
        return true;
    }

    std::mutex mutex_;
    ComPtr<ID2D1Factory1> factory_;
    ComPtr<IDWriteFactory> dwriteFactory_;
    ComPtr<ID3D11Device> d3d_;
    ComPtr<ID3D11DeviceContext> immediate_;
    ComPtr<ID2D1Device> d2dDevice_;
    ComPtr<ID2D1DeviceContext5> d2dContext_;
    ComPtr<ID3D11Texture2D> renderTexture_;
    ComPtr<ID3D11Texture2D> stagingTexture_;
    ComPtr<ID2D1Bitmap1> renderBitmap_;
    UINT currentWidth_;
    UINT currentHeight_;
};

static HRESULT RenderPixels(IStream* stream, UINT width, UINT height, std::vector<BYTE>& pixels, bool transparentBg) {
    return D2DRenderPipeline::Instance().Render(stream, width, height, pixels, transparentBg);
}

HRESULT RenderSvgToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap, bool transparentBg) {
    if (!outBitmap) return E_POINTER;
    *outBitmap = nullptr;
    std::vector<BYTE> pixels;
    HRESULT hr = RenderPixels(stream, width, height, pixels, transparentBg);
    if (FAILED(hr)) return hr;

    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = (LONG)width;
    bi.bmiHeader.biHeight = -(LONG)height;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HDC screen = GetDC(nullptr);
    HBITMAP bmp = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screen);
    if (!bmp || !bits) {
        if (bmp) DeleteObject(bmp);
        return HRESULT_FROM_WIN32(GetLastError());
    }
    std::memcpy(bits, pixels.data(), pixels.size());
    *outBitmap = bmp;
    return S_OK;
}

HRESULT RenderSvgToWindow(IStream* stream, HWND hwnd) {
    if (!stream || !IsWindow(hwnd)) return E_INVALIDARG;
    RECT rc{};
    GetClientRect(hwnd, &rc);
    UINT width = (UINT)(std::max)(1L, rc.right - rc.left);
    UINT height = (UINT)(std::max)(1L, rc.bottom - rc.top);
    HBITMAP bitmap = nullptr;
    HRESULT hr = RenderSvgToBitmap(stream, width, height, &bitmap);
    if (FAILED(hr)) return hr;

    BITMAP bm{};
    GetObjectW(bitmap, sizeof(bm), &bm);
    HDC windowDc = GetDC(hwnd);
    HDC memoryDc = CreateCompatibleDC(windowDc);
    HGDIOBJ old = SelectObject(memoryDc, bitmap);
    BitBlt(windowDc, 0, 0, width, height, memoryDc, 0, 0, SRCCOPY);
    SelectObject(memoryDc, old);
    DeleteDC(memoryDc);
    ReleaseDC(hwnd, windowDc);
    DeleteObject(bitmap);
    return S_OK;
}
