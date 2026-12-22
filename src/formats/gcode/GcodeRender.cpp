// SPDX-License-Identifier: MIT
// GcodeRender.cpp: ShellThumbs thumbnail and preview renderer for gcode formats.
#include "GcodeRender.h"
#include <wincodec.h>
#include <shlwapi.h>
#include <wrl/client.h>
#include <vector>
#include <string>
#include <algorithm>
#include <cmath>
#include <cctype>
extern "C" {
#include "../model3d/puff.h"
}

#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "gdi32.lib")

using Microsoft::WRL::ComPtr;

namespace {

// Base64 decoder
bool DecodeBase64(const std::string& input, std::vector<uint8_t>& out) {
    static const int8_t table[256] = {
        -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
        -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, 62, -1, -1, -1, 63, 52, 53, 54, 55,
        56, 57, 58, 59, 60, 61, -1, -1, -1, -2, -1, -1, -1, 0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12,
        13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, -1, -1, -1, -1, -1, -1, 26, 27, 28, 29, 30, 31, 32,
        33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, -1, -1, -1, -1, -1, -1, -1,
        -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
        -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
        -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
        -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
        -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1};
    out.clear();
    out.reserve(input.size() * 3 / 4);
    uint32_t val = 0;
    int valb = -8;
    for (size_t i = 0; i < input.size(); ++i) {
        uint8_t c = (uint8_t)input[i];
        int8_t d = table[c];
        if (d == -1) continue;
        if (d == -2) break;
        val = (val << 6) | d;
        valb += 6;
        if (valb >= 0) {
            out.push_back((uint8_t)((val >> valb) & 0xFF));
            valb -= 8;
        }
    }
    return !out.empty();
}

// Decode QOI image format
bool DecodeQoi(const uint8_t* bytes, size_t size, UINT& outW, UINT& outH, std::vector<uint32_t>& outPixels) {
    if (!bytes || size < 14 + 8) return false;
    if (bytes[0] != 'q' || bytes[1] != 'o' || bytes[2] != 'i' || bytes[3] != 'f') return false;

    outW = (bytes[4] << 24) | (bytes[5] << 16) | (bytes[6] << 8) | bytes[7];
    outH = (bytes[8] << 24) | (bytes[9] << 16) | (bytes[10] << 8) | bytes[11];
    uint8_t channels = bytes[12];
    if (outW == 0 || outH == 0 || (channels != 3 && channels != 4)) return false;

    size_t totalPixels = (size_t)outW * outH;
    if (outW > 65535 || outH > 65535 || totalPixels > 200'000'000 || totalPixels / 62 > size) return false;
    outPixels.resize(totalPixels);

    uint32_t index[64] = {0};
    uint8_t r = 0, g = 0, b = 0, a = 255;

    size_t p = 14;
    size_t pxIdx = 0;

    while (p < size - 8 && pxIdx < totalPixels) {
        uint8_t b1 = bytes[p++];
        if (b1 == 0xFE) { // QOI_OP_RGB
            r = bytes[p++];
            g = bytes[p++];
            b = bytes[p++];
        } else if (b1 == 0xFF) { // QOI_OP_RGBA
            r = bytes[p++];
            g = bytes[p++];
            b = bytes[p++];
            a = bytes[p++];
        } else if ((b1 & 0xC0) == 0x00) { // QOI_OP_INDEX
            uint32_t c = index[b1 & 0x3F];
            r = (c >> 16) & 0xFF;
            g = (c >> 8) & 0xFF;
            b = c & 0xFF;
            a = (c >> 24) & 0xFF;
        } else if ((b1 & 0xC0) == 0x40) { // QOI_OP_DIFF
            r += ((b1 >> 4) & 0x03) - 2;
            g += ((b1 >> 2) & 0x03) - 2;
            b += (b1 & 0x03) - 2;
        } else if ((b1 & 0xC0) == 0x80) { // QOI_OP_LUMA
            uint8_t b2 = bytes[p++];
            int vg = (b1 & 0x3F) - 32;
            r += (uint8_t)(vg - 8 + ((b2 >> 4) & 0x0F));
            g += (uint8_t)vg;
            b += (uint8_t)(vg - 8 + (b2 & 0x0F));
        } else if ((b1 & 0xC0) == 0xC0) { // QOI_OP_RUN
            int run = (b1 & 0x3F) + 1;
            uint32_t bgra = ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
            for (int i = 0; i < run && pxIdx < totalPixels; ++i) {
                outPixels[pxIdx++] = bgra;
            }
            continue;
        }

        uint32_t bgra = ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
        int idx = (r * 3 + g * 5 + b * 7 + a * 11) % 64;
        index[idx] = bgra;
        outPixels[pxIdx++] = bgra;
    }
    return pxIdx == totalPixels;
}

// Decode WIC memory image (PNG/JPG)
HRESULT DecodeWicImage(const uint8_t* data, size_t size, UINT reqWidth, UINT reqHeight, HBITMAP* outBitmap) {
    if (!data || !size || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;

    ComPtr<IWICImagingFactory> factory;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
    if (FAILED(hr)) return hr;

    ComPtr<IWICStream> wicStream;
    hr = factory->CreateStream(&wicStream);
    if (FAILED(hr)) return hr;

    hr = wicStream->InitializeFromMemory((BYTE*)data, (DWORD)size);
    if (FAILED(hr)) return hr;

    ComPtr<IWICBitmapDecoder> decoder;
    hr = factory->CreateDecoderFromStream(wicStream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder);
    if (FAILED(hr)) return hr;

    ComPtr<IWICBitmapFrameDecode> frame;
    hr = decoder->GetFrame(0, &frame);
    if (FAILED(hr)) return hr;

    UINT origW = 0, origH = 0;
    frame->GetSize(&origW, &origH);
    if (!origW || !origH) return E_FAIL;

    ComPtr<IWICBitmapSource> source = frame;

    if (reqWidth > 0 && reqHeight > 0 && (origW > reqWidth || origH > reqHeight)) {
        float scale = (std::min)((float)reqWidth / origW, (float)reqHeight / origH);
        UINT targetW = (std::max)(1U, (UINT)(origW * scale));
        UINT targetH = (std::max)(1U, (UINT)(origH * scale));

        ComPtr<IWICBitmapScaler> scaler;
        if (SUCCEEDED(factory->CreateBitmapScaler(&scaler))) {
            if (SUCCEEDED(scaler->Initialize(source.Get(), targetW, targetH, WICBitmapInterpolationModeFant))) {
                source = scaler;
            }
        }
    }

    ComPtr<IWICFormatConverter> converter;
    hr = factory->CreateFormatConverter(&converter);
    if (FAILED(hr)) return hr;

    hr = converter->Initialize(source.Get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0.0,
                               WICBitmapPaletteTypeCustom);
    if (FAILED(hr)) return hr;

    UINT finalW = 0, finalH = 0;
    converter->GetSize(&finalW, &finalH);

    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = (LONG)finalW;
    bi.bmiHeader.biHeight = -(LONG)finalH; // top-down
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HDC screenDC = GetDC(nullptr);
    HBITMAP hBmp = CreateDIBSection(screenDC, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screenDC);

    if (hBmp && bits) {
        UINT stride = finalW * 4;
        UINT bufferSize = stride * finalH;
        hr = converter->CopyPixels(nullptr, stride, bufferSize, (BYTE*)bits);
        if (SUCCEEDED(hr)) {
            uint32_t* px = reinterpret_cast<uint32_t*>(bits);
            size_t total = (size_t)finalW * finalH;
            bool hasAlpha = false;
            for (size_t i = 0; i < total; ++i) {
                if ((px[i] & 0xFF000000) != 0) {
                    hasAlpha = true;
                    break;
                }
            }
            if (!hasAlpha) {
                for (size_t i = 0; i < total; ++i)
                    px[i] |= 0xFF000000;
            }
            *outBitmap = hBmp;
            return S_OK;
        }
        DeleteObject(hBmp);
    }
    return E_FAIL;
}

enum class GcodeThumbType { PNG, JPG, QOI };

struct GcodeThumbCandidate {
    GcodeThumbType type;
    int width{0};
    int height{0};
    std::string b64Data;
};

bool ExtractGcodeThumbnailFromBuffer(const char* data, size_t size, UINT reqW, UINT reqH, HBITMAP* outBmp) {
    if (!data || size == 0 || !outBmp) return false;

    std::vector<GcodeThumbCandidate> candidates;

    const char* p = data;
    const char* end = data + size;

    while (p < end) {
        while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n'))
            ++p;
        if (p >= end) break;

        const char* lineStart = p;
        while (p < end && *p != '\n')
            ++p;
        const char* lineEnd = p;
        if (p < end && *p == '\n') ++p;

        std::string line(lineStart, lineEnd);
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t'))
            line.pop_back();

        // Case-insensitive search for "thumbnail"
        std::string lowerLine = line;
        for (char& c : lowerLine)
            c = (char)tolower((unsigned char)c);

        size_t tbPos = lowerLine.find("thumbnail");
        if (tbPos != std::string::npos && lowerLine.find("begin", tbPos) != std::string::npos) {
            GcodeThumbType type = GcodeThumbType::PNG;
            if (lowerLine.find("jpg", tbPos) != std::string::npos ||
                lowerLine.find("jpeg", tbPos) != std::string::npos) {
                type = GcodeThumbType::JPG;
            } else if (lowerLine.find("qoi", tbPos) != std::string::npos) {
                type = GcodeThumbType::QOI;
            }

            int tw = 0, th = 0;
            size_t xPos = line.find('x', tbPos);
            if (xPos != std::string::npos) {
                size_t numStart = xPos;
                while (numStart > 0 && isdigit((unsigned char)line[numStart - 1]))
                    numStart--;
                tw = atoi(line.c_str() + numStart);
                th = atoi(line.c_str() + xPos + 1);
            }

            GcodeThumbCandidate cand;
            cand.type = type;
            cand.width = tw;
            cand.height = th;

            // Collect lines until "thumbnail end"
            while (p < end) {
                const char* curLineStart = p;
                while (p < end && *p != '\n')
                    ++p;
                const char* curLineEnd = p;
                if (p < end && *p == '\n') ++p;

                std::string curLine(curLineStart, curLineEnd);
                while (!curLine.empty() && (curLine.back() == '\r' || curLine.back() == ' ' || curLine.back() == '\t'))
                    curLine.pop_back();

                std::string lowerCur = curLine;
                for (char& c : lowerCur)
                    c = (char)tolower((unsigned char)c);
                if (lowerCur.find("thumbnail") != std::string::npos && lowerCur.find("end") != std::string::npos) {
                    break;
                }

                // Strip comment prefixes: ';' or '#' and whitespace
                size_t cs = 0;
                while (cs < curLine.size() &&
                       (curLine[cs] == ';' || curLine[cs] == '#' || curLine[cs] == ' ' || curLine[cs] == '\t'))
                    cs++;
                cand.b64Data.append(curLine.data() + cs, curLine.size() - cs);
            }

            if (!cand.b64Data.empty()) {
                candidates.push_back(std::move(cand));
            }
        }
    }

    if (candidates.empty()) return false;

    // Sort by resolution descending (largest candidate first)
    std::sort(candidates.begin(), candidates.end(), [](const GcodeThumbCandidate& a, const GcodeThumbCandidate& b) {
        int areaA = a.width * a.height;
        int areaB = b.width * b.height;
        if (areaA != areaB) return areaA > areaB;
        return a.b64Data.size() > b.b64Data.size();
    });

    for (const auto& cand : candidates) {
        std::vector<uint8_t> imgBytes;
        if (!DecodeBase64(cand.b64Data, imgBytes)) continue;

        if (cand.type == GcodeThumbType::QOI) {
            UINT qw = 0, qh = 0;
            std::vector<uint32_t> pixels;
            if (DecodeQoi(imgBytes.data(), imgBytes.size(), qw, qh, pixels)) {
                BITMAPINFO bi{};
                bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                bi.bmiHeader.biWidth = (LONG)qw;
                bi.bmiHeader.biHeight = -(LONG)qh;
                bi.bmiHeader.biPlanes = 1;
                bi.bmiHeader.biBitCount = 32;
                bi.bmiHeader.biCompression = BI_RGB;

                void* bits = nullptr;
                HDC screenDC = GetDC(nullptr);
                HBITMAP hBmp = CreateDIBSection(screenDC, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
                ReleaseDC(nullptr, screenDC);
                if (hBmp && bits) {
                    memcpy(bits, pixels.data(), (size_t)qw * qh * 4);
                    *outBmp = hBmp;
                    return true;
                }
            }
        } else {
            if (SUCCEEDED(DecodeWicImage(imgBytes.data(), imgBytes.size(), reqW, reqH, outBmp))) {
                return true;
            }
        }
    }

    return false;
}

// Fallback Toolpath Renderer
struct Point3D {
    float x, y, z;
};
struct ToolpathSegment {
    Point3D p0, p1;
    bool isExtrusion;
    bool isRapid;
};

bool RenderToolpathFallback(const char* data, size_t size, UINT width, UINT height, HBITMAP* outBmp) {
    if (!data || size == 0 || width == 0 || height == 0 || !outBmp) return false;

    std::vector<ToolpathSegment> segments;
    segments.reserve(65536);

    Point3D curPt{0, 0, 0};
    float curE = 0;

    Point3D bMin{1e9f, 1e9f, 1e9f};
    Point3D bMax{-1e9f, -1e9f, -1e9f};
    size_t extrusionCount = 0;

    const char* p = data;
    const char* end = data + size;

    long lastGCmd = 0;
    bool isRelative = false; // G90 default
    float unitScale = 1.0f;  // G21 default (mm)

    const float PI_F = 3.14159265358979323846f;

    while (p < end) {
        while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n'))
            ++p;
        if (p >= end) break;

        if (*p == '%' || *p == ':') {
            while (p < end && *p != '\n')
                ++p;
            continue;
        }

        long gCmd = lastGCmd;
        Point3D newPt = curPt;
        float newE = curE;
        bool hasMove = false;
        bool hasX = false, hasY = false, hasZ = false;
        bool hasI = false, hasJ = false, hasR = false;
        float arcI = 0, arcJ = 0, arcR = 0;

        while (p < end && *p != '\r' && *p != '\n') {
            while (p < end && (*p == ' ' || *p == '\t'))
                ++p;
            if (p >= end || *p == '\r' || *p == '\n') break;

            if (*p == ';') {
                while (p < end && *p != '\r' && *p != '\n')
                    ++p;
                break;
            }

            if (*p == '(') {
                while (p < end && *p != ')' && *p != '\r' && *p != '\n')
                    ++p;
                if (p < end && *p == ')') ++p;
                continue;
            }

            char letter = (char)toupper((unsigned char)*p);
            if (letter >= 'A' && letter <= 'Z') {
                ++p;
                char* nxt = nullptr;
                float val = strtof(p, &nxt);
                if (nxt != p) {
                    p = nxt;
                    if (letter == 'G') {
                        long code = (long)val;
                        if (code == 0 || code == 1 || code == 2 || code == 3) {
                            gCmd = code;
                            lastGCmd = code;
                        } else if (code == 90) {
                            isRelative = false;
                        } else if (code == 91) {
                            isRelative = true;
                        } else if (code == 20) {
                            unitScale = 25.4f; // Inches
                        } else if (code == 21) {
                            unitScale = 1.0f; // Millimeters
                        }
                    } else if (letter == 'X') {
                        newPt.x = isRelative ? (curPt.x + val * unitScale) : (val * unitScale);
                        hasX = true;
                        hasMove = true;
                    } else if (letter == 'Y') {
                        newPt.y = isRelative ? (curPt.y + val * unitScale) : (val * unitScale);
                        hasY = true;
                        hasMove = true;
                    } else if (letter == 'Z') {
                        newPt.z = isRelative ? (curPt.z + val * unitScale) : (val * unitScale);
                        hasZ = true;
                        hasMove = true;
                    } else if (letter == 'I') {
                        arcI = val * unitScale;
                        hasI = true;
                    } else if (letter == 'J') {
                        arcJ = val * unitScale;
                        hasJ = true;
                    } else if (letter == 'R') {
                        arcR = val * unitScale;
                        hasR = true;
                    } else if (letter == 'E') {
                        newE = val;
                    }
                }
            } else {
                ++p;
            }
        }

        if (hasMove || hasI || hasJ || hasR) {
            bool isExtrusion = (gCmd == 1 && newE > curE);
            bool isRapid = (gCmd == 0);
            if (isExtrusion) {
                extrusionCount++;
            }

            if ((gCmd == 2 || gCmd == 3) && (hasI || hasJ || hasR || hasMove)) {
                // Arc interpolation (G2 CW, G3 CCW)
                float cx = curPt.x;
                float cy = curPt.y;
                float r = 0.0f;

                if (hasI || hasJ) {
                    cx = curPt.x + arcI;
                    cy = curPt.y + arcJ;
                    r = sqrtf(arcI * arcI + arcJ * arcJ);
                } else if (hasR && fabsf(arcR) > 1e-4f) {
                    r = fabsf(arcR);
                    float dx = newPt.x - curPt.x;
                    float dy = newPt.y - curPt.y;
                    float d = sqrtf(dx * dx + dy * dy);
                    if (d > 0.0f && d <= 2.0f * r) {
                        float h = sqrtf((std::max)(0.0f, r * r - (d * 0.5f) * (d * 0.5f)));
                        float midX = (curPt.x + newPt.x) * 0.5f;
                        float midY = (curPt.y + newPt.y) * 0.5f;
                        float sign = (gCmd == 2) ? 1.0f : -1.0f;
                        if (arcR < 0.0f) sign = -sign;
                        cx = midX + sign * h * (-dy / d);
                        cy = midY + sign * h * (dx / d);
                    }
                }

                if (r > 1e-4f) {
                    float startAngle = atan2f(curPt.y - cy, curPt.x - cx);
                    float endAngle = atan2f(newPt.y - cy, newPt.x - cx);
                    float sweep = endAngle - startAngle;

                    if (fabsf(curPt.x - newPt.x) < 1e-4f && fabsf(curPt.y - newPt.y) < 1e-4f && (hasI || hasJ)) {
                        // Full 360 circle
                        sweep = (gCmd == 2) ? (-2.0f * PI_F) : (2.0f * PI_F);
                    } else if (gCmd == 2) { // CW
                        while (sweep >= 0.0f)
                            sweep -= 2.0f * PI_F;
                    } else { // CCW
                        while (sweep <= 0.0f)
                            sweep += 2.0f * PI_F;
                    }

                    int steps = (std::clamp)((int)(fabsf(sweep) * 8.0f), 8, 32);
                    Point3D prevArcPt = curPt;

                    for (int s = 1; s <= steps; ++s) {
                        float t = (float)s / (float)steps;
                        float ang = startAngle + sweep * t;
                        Point3D arcPt;
                        arcPt.x = cx + r * cosf(ang);
                        arcPt.y = cy + r * sinf(ang);
                        arcPt.z = curPt.z + (newPt.z - curPt.z) * t;

                        segments.push_back({prevArcPt, arcPt, isExtrusion, isRapid});
                        prevArcPt = arcPt;
                    }
                } else {
                    segments.push_back({curPt, newPt, isExtrusion, isRapid});
                }
            } else if (gCmd == 0 || gCmd == 1) {
                segments.push_back({curPt, newPt, isExtrusion, isRapid});
            }

            curPt = newPt;
            curE = newE;

            if (segments.size() >= 150000) break;
        }
    }

    if (segments.empty()) return false;

    if (extrusionCount > 0) {
        for (const auto& s : segments) {
            if (s.isExtrusion) {
                bMin.x = (std::min)(bMin.x, (std::min)(s.p0.x, s.p1.x));
                bMax.x = (std::max)(bMax.x, (std::max)(s.p0.x, s.p1.x));
                bMin.y = (std::min)(bMin.y, (std::min)(s.p0.y, s.p1.y));
                bMax.y = (std::max)(bMax.y, (std::max)(s.p0.y, s.p1.y));
                bMin.z = (std::min)(bMin.z, (std::min)(s.p0.z, s.p1.z));
                bMax.z = (std::max)(bMax.z, (std::max)(s.p0.z, s.p1.z));
            }
        }
    } else {
        // CNC mode (no E words): compute bounding box from cutting moves (G1, G2, G3)
        size_t cutCount = 0;
        for (const auto& s : segments) {
            if (!s.isRapid) {
                cutCount++;
                bMin.x = (std::min)(bMin.x, (std::min)(s.p0.x, s.p1.x));
                bMax.x = (std::max)(bMax.x, (std::max)(s.p0.x, s.p1.x));
                bMin.y = (std::min)(bMin.y, (std::min)(s.p0.y, s.p1.y));
                bMax.y = (std::max)(bMax.y, (std::max)(s.p0.y, s.p1.y));
                bMin.z = (std::min)(bMin.z, (std::min)(s.p0.z, s.p1.z));
                bMax.z = (std::max)(bMax.z, (std::max)(s.p0.z, s.p1.z));
            }
        }
        if (cutCount == 0) {
            for (const auto& s : segments) {
                bMin.x = (std::min)(bMin.x, (std::min)(s.p0.x, s.p1.x));
                bMax.x = (std::max)(bMax.x, (std::max)(s.p0.x, s.p1.x));
                bMin.y = (std::min)(bMin.y, (std::min)(s.p0.y, s.p1.y));
                bMax.y = (std::max)(bMax.y, (std::max)(s.p0.y, s.p1.y));
                bMin.z = (std::min)(bMin.z, (std::min)(s.p0.z, s.p1.z));
                bMax.z = (std::max)(bMax.z, (std::max)(s.p0.z, s.p1.z));
            }
        }
    }

    if (bMin.x > bMax.x) return false;

    // Create 32-bit DIB section
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = (LONG)width;
    bi.bmiHeader.biHeight = -(LONG)height; // top-down
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HDC screenDC = GetDC(nullptr);
    HBITMAP hBmp = CreateDIBSection(screenDC, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HDC memDC = CreateCompatibleDC(screenDC);
    ReleaseDC(nullptr, screenDC);

    HGDIOBJ oldBmp = SelectObject(memDC, hBmp);

    // Studio dark background #1A1D20
    bool isCnc = (extrusionCount == 0);
    HBRUSH bgBrush = CreateSolidBrush(isCnc ? RGB(255, 255, 255) : RGB(26, 29, 32));
    RECT rc{0, 0, (LONG)width, (LONG)height};
    FillRect(memDC, &rc, bgBrush);
    DeleteObject(bgBrush);

    float centerX = (bMin.x + bMax.x) * 0.5f;
    float centerY = (bMin.y + bMax.y) * 0.5f;
    float centerZ = (bMin.z + bMax.z) * 0.5f;
    float extentX = bMax.x - bMin.x;
    float extentY = bMax.y - bMin.y;
    float extentZ = bMax.z - bMin.z;

    const float cosA = cosf(35.0f * PI_F / 180.0f);
    const float sinA = sinf(35.0f * PI_F / 180.0f);
    const float cosB = cosf(22.0f * PI_F / 180.0f);
    const float sinB = sinf(22.0f * PI_F / 180.0f);

    auto ProjectPt = [&](const Point3D& pt) -> POINT {
        if (isCnc) {
            // CNC top-down XY mode: fit aspect-preserved with 6% margin
            float availW = (float)width * 0.88f;
            float availH = (float)height * 0.88f;
            float wDim = (extentX > 0.001f) ? extentX : 1.0f;
            float hDim = (extentY > 0.001f) ? extentY : 1.0f;
            float scale = (std::min)(availW / wDim, availH / hDim);

            int sx = (int)(width * 0.5f + (pt.x - centerX) * scale);
            int sy = (int)(height * 0.5f - (pt.y - centerY) * scale); // CAD/CNC Y is up
            return {sx, sy};
        } else {
            // 3D printer isometric view
            float dx = pt.x - centerX;
            float dy = pt.y - centerY;
            float dz = pt.z - centerZ;

            float px = dx * cosA - dy * sinA;
            float py = (dx * sinA + dy * cosA) * sinB - dz * cosB;

            float maxDim = (std::max)(extentX, (std::max)(extentY, extentZ));
            if (maxDim <= 0.001f) maxDim = 1.0f;
            float scale = ((std::min)(width, height) * 0.78f) / maxDim;

            int sx = (int)(width * 0.5f + px * scale);
            int sy = (int)(height * 0.5f + py * scale);
            return {sx, sy};
        }
    };

    float zRange = (std::max)(1.0f, bMax.z - bMin.z);

    HPEN layerPens[16];
    if (isCnc) {
        // High-contrast clean black vector paths on white paper for CNC toolpaths
        for (int i = 0; i < 16; ++i) {
            layerPens[i] = CreatePen(PS_SOLID, 1, RGB(0, 0, 0));
        }
    } else {
        // 16-step layer gradient pens: Cyan (#00E5FF) -> Amber/Orange (#FFA000)
        for (int i = 0; i < 16; ++i) {
            float t = (float)i / 15.0f;
            int r = (int)(0 + t * 255.0f);
            int g = (int)(229.0f - t * 69.0f);
            int b = (int)(255.0f - t * 255.0f);
            layerPens[i] = CreatePen(PS_SOLID, 1, RGB(r, g, b));
        }
    }

    HPEN travelPen = isCnc ? CreatePen(PS_DOT, 1, RGB(180, 180, 180)) : CreatePen(PS_DOT, 1, RGB(48, 56, 68));
    SelectObject(memDC, layerPens[0]);

    // Draw travel lines first so cutting paths overlay clearly
    for (const auto& seg : segments) {
        if (seg.isRapid) {
            if (extrusionCount > 0) continue; // Skip 3D printing travel lines
            POINT p0 = ProjectPt(seg.p0);
            POINT p1 = ProjectPt(seg.p1);
            SelectObject(memDC, travelPen);
            MoveToEx(memDC, p0.x, p0.y, nullptr);
            LineTo(memDC, p1.x, p1.y);
        }
    }

    // Draw cutting paths
    for (const auto& seg : segments) {
        if (!seg.isRapid) {
            POINT p0 = ProjectPt(seg.p0);
            POINT p1 = ProjectPt(seg.p1);

            float zNorm = (seg.p1.z - bMin.z) / zRange;
            int penIdx = (std::clamp)((int)(zNorm * 15.99f), 0, 15);
            SelectObject(memDC, layerPens[penIdx]);
            MoveToEx(memDC, p0.x, p0.y, nullptr);
            LineTo(memDC, p1.x, p1.y);
        }
    }

    for (int i = 0; i < 16; ++i)
        DeleteObject(layerPens[i]);
    DeleteObject(travelPen);

    SelectObject(memDC, oldBmp);
    DeleteDC(memDC);

    // Enforce 100% opaque alpha on all pixels so Windows Explorer compositor displays the thumbnail
    if (bits) {
        uint32_t* px = reinterpret_cast<uint32_t*>(bits);
        size_t total = (size_t)width * height;
        for (size_t i = 0; i < total; ++i) {
            px[i] |= 0xFF000000;
        }
    }

    *outBmp = hBmp;
    return true;
}

// Fast read buffer helper
bool ReadGcodeSource(LPCWSTR filePath, IStream* stream, std::vector<char>& outBuf) {
    if (stream) {
        STATSTG stat{};
        if (SUCCEEDED(stream->Stat(&stat, STATFLAG_NONAME)) && stat.cbSize.QuadPart > 0) {
            size_t total = (size_t)stat.cbSize.QuadPart;
            // Cap to 64MB for safety
            size_t readLen = (std::min)(total, (size_t)64 * 1024 * 1024);
            outBuf.resize(readLen);
            LARGE_INTEGER zero{};
            stream->Seek(zero, STREAM_SEEK_SET, nullptr);
            ULONG bytesRead = 0;
            if (SUCCEEDED(stream->Read(outBuf.data(), (ULONG)readLen, &bytesRead)) && bytesRead > 0) {
                outBuf.resize(bytesRead);
                outBuf.push_back(0); // strtof must find an end
                outBuf.pop_back();
                return true;
            }
        }
    }

    if (filePath && *filePath) {
        HANDLE hFile = CreateFileW(filePath, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (hFile != INVALID_HANDLE_VALUE) {
            LARGE_INTEGER liSize;
            if (GetFileSizeEx(hFile, &liSize) && liSize.QuadPart > 0) {
                size_t total = (size_t)liSize.QuadPart;
                size_t readLen = (std::min)(total, (size_t)64 * 1024 * 1024);
                outBuf.resize(readLen);
                DWORD bytesRead = 0;
                ReadFile(hFile, outBuf.data(), (DWORD)readLen, &bytesRead, nullptr);
                CloseHandle(hFile);
                if (bytesRead > 0) {
                    outBuf.resize(bytesRead);
                    outBuf.push_back(0);
                    outBuf.pop_back();
                    return true;
                }
            } else {
                CloseHandle(hFile);
            }
        }
    }

    return false;
}

} // namespace

HRESULT RenderGcodeStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!stream || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;

    std::vector<char> buf;
    if (!ReadGcodeSource(nullptr, stream, buf)) return E_FAIL;

    // 1. Try embedded thumbnail
    if (ExtractGcodeThumbnailFromBuffer(buf.data(), buf.size(), width, height, outBitmap)) {
        return S_OK;
    }

    // 2. Fallback to 3D toolpath rendering
    if (RenderToolpathFallback(buf.data(), buf.size(), width, height, outBitmap)) {
        return S_OK;
    }

    return E_FAIL;
}

HRESULT RenderGcodeToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!filePath || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;

    std::vector<char> buf;
    if (!ReadGcodeSource(filePath, nullptr, buf)) return E_FAIL;

    // 1. Try embedded thumbnail
    if (ExtractGcodeThumbnailFromBuffer(buf.data(), buf.size(), width, height, outBitmap)) {
        return S_OK;
    }

    // 2. Fallback to 3D toolpath rendering
    if (RenderToolpathFallback(buf.data(), buf.size(), width, height, outBitmap)) {
        return S_OK;
    }

    return E_FAIL;
}

HRESULT RenderGcodeStreamToWindow(IStream* stream, HWND hwnd) {
    if (!stream || !IsWindow(hwnd)) return E_INVALIDARG;

    RECT rc{};
    GetClientRect(hwnd, &rc);
    UINT width = (UINT)(std::max)(1L, rc.right - rc.left);
    UINT height = (UINT)(std::max)(1L, rc.bottom - rc.top);

    HBITMAP bitmap = nullptr;
    HRESULT hr = RenderGcodeStreamToBitmap(stream, width, height, &bitmap);
    if (FAILED(hr)) return hr;

    HDC windowDc = GetDC(hwnd);
    HDC memoryDc = CreateCompatibleDC(windowDc);
    HGDIOBJ old = SelectObject(memoryDc, bitmap);

    BITMAP bm{};
    GetObjectW(bitmap, sizeof(bm), &bm);

    COLORREF bgCol = GetPixel(memoryDc, 0, 0);
    HBRUSH bgBrush = CreateSolidBrush(bgCol != CLR_INVALID ? bgCol : RGB(26, 29, 32));
    FillRect(windowDc, &rc, bgBrush);
    DeleteObject(bgBrush);

    const int kPadX = 30;
    int availW = (std::max)(1, (int)width - (kPadX * 2));
    int availH = (std::max)(1, (int)height);
    float scale = (std::min)((float)availW / bm.bmWidth, (float)availH / bm.bmHeight);
    int destW = (int)(bm.bmWidth * scale);
    int destH = (int)(bm.bmHeight * scale);
    int destX = kPadX + (availW - destW) / 2;
    int destY = (availH - destH) / 2;

    SetStretchBltMode(windowDc, HALFTONE);
    StretchBlt(windowDc, destX, destY, destW, destH, memoryDc, 0, 0, bm.bmWidth, bm.bmHeight, SRCCOPY);

    SelectObject(memoryDc, old);
    DeleteDC(memoryDc);
    ReleaseDC(hwnd, windowDc);
    DeleteObject(bitmap);
    return S_OK;
}

HRESULT RenderGcodeToWindow(const wchar_t* filePath, HWND hwnd) {
    if (!filePath || !IsWindow(hwnd)) return E_INVALIDARG;

    ComPtr<IStream> stream;
    HRESULT hr = SHCreateStreamOnFileEx(filePath, STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL, FALSE,
                                        nullptr, &stream);
    if (FAILED(hr)) return hr;

    return RenderGcodeStreamToWindow(stream.Get(), hwnd);
}

// ─────────────────────────────────────────────────────────────────────────────
// Binary G-code (.bgcode) Support
// ─────────────────────────────────────────────────────────────────────────────

static bool ExtractBgcodeThumbnail(const uint8_t* bytes, size_t size, UINT reqW, UINT reqH, HBITMAP* outBmp) {
    if (!bytes || size < 10 || !outBmp) return false;

    uint32_t magic = *(const uint32_t*)(bytes);
    if (magic != 0x45444347) return false; // "GCDE"

    uint16_t checksumType = *(const uint16_t*)(bytes + 8);
    size_t checksumSize = (checksumType == 1) ? 4 : 0;

    size_t offset = 10;
    struct ThumbCand {
        uint16_t width{0};
        uint16_t height{0};
        uint16_t format{0}; // 0 = PNG, 1 = JPG, 2 = QOI
        uint16_t compType{0};
        uint32_t uncompSize{0};
        size_t dataOffset{0};
        size_t dataSize{0};
    };
    std::vector<ThumbCand> thumbs;

    while (offset + 8 <= size) {
        uint16_t blockType = *(const uint16_t*)(bytes + offset);
        uint16_t compType = *(const uint16_t*)(bytes + offset + 2);
        uint32_t uncompSize = *(const uint32_t*)(bytes + offset + 4);
        offset += 8;

        uint32_t compSize = uncompSize;
        if (compType != 0) {
            if (offset + 4 > size) break;
            compSize = *(const uint32_t*)(bytes + offset);
            offset += 4;
        }

        if (blockType == 5) { // Thumbnail Block
            if (offset + 6 > size) break;
            uint16_t tFmt = *(const uint16_t*)(bytes + offset);
            uint16_t tW = *(const uint16_t*)(bytes + offset + 2);
            uint16_t tH = *(const uint16_t*)(bytes + offset + 4);
            offset += 6;

            if (offset + compSize <= size) {
                thumbs.push_back({tW, tH, tFmt, compType, uncompSize, offset, (size_t)compSize});
            }
        } else if (blockType <= 4) {
            offset += 2;
        }

        offset += compSize + checksumSize;
    }

    if (thumbs.empty()) return false;

    // Pick largest thumbnail resolution
    std::sort(thumbs.begin(), thumbs.end(),
              [](const ThumbCand& a, const ThumbCand& b) { return (a.width * a.height) > (b.width * b.height); });

    const auto& best = thumbs.front();
    const uint8_t* rawData = bytes + best.dataOffset;
    size_t rawLen = best.dataSize;

    std::vector<uint8_t> decompressed;
    if (best.compType == 1 && best.uncompSize > 0 && best.uncompSize <= 128 * 1024 * 1024) { // Deflate
        decompressed.resize(best.uncompSize);
        unsigned long destLen = best.uncompSize;
        unsigned long srcLen = (unsigned long)rawLen;
        const unsigned char* srcPtr = rawData;
        if (rawLen > 2 && (srcPtr[0] == 0x78)) { // Skip zlib header if present
            srcPtr += 2;
            srcLen -= 2;
        }
        if (puff(decompressed.data(), &destLen, srcPtr, &srcLen) == 0) {
            rawData = decompressed.data();
            rawLen = destLen;
        }
    }

    if (best.format == 2) { // QOI
        UINT qw = 0, qh = 0;
        std::vector<uint32_t> pixels;
        if (DecodeQoi(rawData, rawLen, qw, qh, pixels)) {
            BITMAPINFO bi{};
            bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bi.bmiHeader.biWidth = (LONG)qw;
            bi.bmiHeader.biHeight = -(LONG)qh;
            bi.bmiHeader.biPlanes = 1;
            bi.bmiHeader.biBitCount = 32;
            bi.bmiHeader.biCompression = BI_RGB;

            void* bits = nullptr;
            HDC screenDC = GetDC(nullptr);
            HBITMAP hBmp = CreateDIBSection(screenDC, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
            ReleaseDC(nullptr, screenDC);
            if (hBmp && bits) {
                memcpy(bits, pixels.data(), (size_t)qw * qh * 4);
                *outBmp = hBmp;
                return true;
            }
        }
    } else { // PNG / JPG
        if (SUCCEEDED(DecodeWicImage(rawData, rawLen, reqW, reqH, outBmp))) {
            return true;
        }
    }

    return false;
}

HRESULT RenderBgcodeStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!stream || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;

    STATSTG stat{};
    if (FAILED(stream->Stat(&stat, STATFLAG_NONAME)) || stat.cbSize.QuadPart == 0) return E_FAIL;

    std::vector<uint8_t> buf((size_t)stat.cbSize.QuadPart);
    LARGE_INTEGER zero{};
    stream->Seek(zero, STREAM_SEEK_SET, nullptr);
    ULONG bytesRead = 0;
    stream->Read(buf.data(), (ULONG)buf.size(), &bytesRead);
    if (bytesRead == 0) return E_FAIL;
    buf.resize(bytesRead);

    if (ExtractBgcodeThumbnail(buf.data(), buf.size(), width, height, outBitmap)) {
        return S_OK;
    }

    return E_FAIL;
}

HRESULT RenderBgcodeToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!filePath || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;

    ComPtr<IStream> stream;
    HRESULT hr = SHCreateStreamOnFileEx(filePath, STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL, FALSE,
                                        nullptr, &stream);
    if (FAILED(hr)) return hr;

    return RenderBgcodeStreamToBitmap(stream.Get(), width, height, outBitmap);
}

HRESULT RenderBgcodeStreamToWindow(IStream* stream, HWND hwnd) {
    if (!stream || !IsWindow(hwnd)) return E_INVALIDARG;

    RECT rc{};
    GetClientRect(hwnd, &rc);
    UINT width = (UINT)(std::max)(1L, rc.right - rc.left);
    UINT height = (UINT)(std::max)(1L, rc.bottom - rc.top);

    HBITMAP bitmap = nullptr;
    HRESULT hr = RenderBgcodeStreamToBitmap(stream, width, height, &bitmap);
    if (FAILED(hr)) return hr;

    HDC windowDc = GetDC(hwnd);
    HDC memoryDc = CreateCompatibleDC(windowDc);
    HGDIOBJ old = SelectObject(memoryDc, bitmap);

    BITMAP bm{};
    GetObjectW(bitmap, sizeof(bm), &bm);

    HBRUSH bgBrush = CreateSolidBrush(RGB(26, 29, 32));
    FillRect(windowDc, &rc, bgBrush);
    DeleteObject(bgBrush);

    const int kPadX = 30;
    int availW = (std::max)(1, (int)width - (kPadX * 2));
    int availH = (std::max)(1, (int)height);
    float scale = (std::min)((float)availW / bm.bmWidth, (float)availH / bm.bmHeight);
    int destW = (int)(bm.bmWidth * scale);
    int destH = (int)(bm.bmHeight * scale);
    int destX = kPadX + (availW - destW) / 2;
    int destY = (availH - destH) / 2;

    SetStretchBltMode(windowDc, HALFTONE);
    StretchBlt(windowDc, destX, destY, destW, destH, memoryDc, 0, 0, bm.bmWidth, bm.bmHeight, SRCCOPY);

    SelectObject(memoryDc, old);
    DeleteDC(memoryDc);
    ReleaseDC(hwnd, windowDc);
    DeleteObject(bitmap);
    return S_OK;
}

HRESULT RenderBgcodeToWindow(const wchar_t* filePath, HWND hwnd) {
    if (!filePath || !IsWindow(hwnd)) return E_INVALIDARG;

    ComPtr<IStream> stream;
    HRESULT hr = SHCreateStreamOnFileEx(filePath, STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL, FALSE,
                                        nullptr, &stream);
    if (FAILED(hr)) return hr;

    return RenderBgcodeStreamToWindow(stream.Get(), hwnd);
}
