// SPDX-License-Identifier: MIT
// VectorRender.cpp: ShellThumbs thumbnail and preview renderer for vector formats.
#include "VectorRender.h"
#include <wincodec.h>
#include <shlwapi.h>
#include <vector>
#include <string>
#include <algorithm>

#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")

namespace {

static bool DecodeBase64(const std::string& input, std::vector<uint8_t>& out) {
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
        if (input[i] == '&') {
            size_t semi = input.find(';', i);
            if (semi != std::string::npos && semi - i <= 6) {
                i = semi;
                continue;
            }
        }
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

static bool ExtractXmpThumbnail(IStream* stream, std::vector<uint8_t>& imageBytes) {
    if (!stream) return false;
    STATSTG stat{};
    if (FAILED(stream->Stat(&stat, STATFLAG_NONAME))) return false;
    ULONGLONG total = stat.cbSize.QuadPart;
    if (total < 100) return false;

    // Scan up to 4 MB for XMP metadata
    DWORD scanLimit = (DWORD)(std::min<ULONGLONG>)(total, 4 * 1024 * 1024);
    std::string buf(scanLimit, '\0');

    LARGE_INTEGER zero{};
    stream->Seek(zero, STREAM_SEEK_SET, nullptr);
    ULONG readBytes = 0;
    if (FAILED(stream->Read(&buf[0], scanLimit, &readBytes)) || readBytes < 100) return false;
    buf.resize(readBytes);

    static const char* const tags[] = {"<xmpGImg:image>", "<xapGImg:image>", "<xmpG:image>"};
    static const char* const endTags[] = {"</xmpGImg:image>", "</xapGImg:image>", "</xmpG:image>"};

    for (int t = 0; t < 3; ++t) {
        size_t p = buf.find(tags[t]);
        if (p != std::string::npos) {
            p += strlen(tags[t]);
            size_t endP = buf.find(endTags[t], p);
            if (endP != std::string::npos && endP > p) {
                std::string b64 = buf.substr(p, endP - p);
                if (DecodeBase64(b64, imageBytes)) {
                    return true;
                }
            }
        }
    }
    return false;
}

static bool ExtractEpsTiffThumbnail(IStream* stream, std::vector<uint8_t>& imageBytes) {
    if (!stream) return false;
    LARGE_INTEGER zero{};
    stream->Seek(zero, STREAM_SEEK_SET, nullptr);

    uint8_t hdr[32];
    ULONG readBytes = 0;
    if (FAILED(stream->Read(hdr, 30, &readBytes)) || readBytes < 30) return false;

    uint32_t magic = *(uint32_t*)&hdr[0];
    if (magic != 0xC5D0D3C6 && magic != 0xC6D3D0C5) return false;

    uint32_t tiffPos = *(uint32_t*)&hdr[20];
    uint32_t tiffLen = *(uint32_t*)&hdr[24];

    if (tiffPos > 0 && tiffLen > 0) {
        LARGE_INTEGER pos{};
        pos.QuadPart = tiffPos;
        if (SUCCEEDED(stream->Seek(pos, STREAM_SEEK_SET, nullptr))) {
            imageBytes.resize(tiffLen);
            if (SUCCEEDED(stream->Read(imageBytes.data(), tiffLen, &readBytes)) && readBytes == tiffLen) {
                return true;
            }
        }
    }
    return false;
}

// Extract raster image from PostScript DisplayImage or %%BeginPreview / image data
static bool ExtractEpsRasterImage(IStream* stream, UINT reqWidth, UINT reqHeight, HBITMAP* outBitmap);

// Render PostScript vector path primitives (moveto, lineto, curveto, closepath, stroke, fill)
static bool RenderEpsVectorStream(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!stream || !outBitmap || width == 0 || height == 0) return false;
    *outBitmap = nullptr;

    STATSTG stat{};
    if (FAILED(stream->Stat(&stat, STATFLAG_NONAME))) return false;
    ULONGLONG total = stat.cbSize.QuadPart;
    if (total < 20) return false;

    // Read up to 32 MB of vector instructions
    DWORD readLimit = (DWORD)(std::min<ULONGLONG>)(total, 32 * 1024 * 1024);
    std::string buf(readLimit, '\0');
    LARGE_INTEGER zero{};
    stream->Seek(zero, STREAM_SEEK_SET, nullptr);
    ULONG readBytes = 0;
    if (FAILED(stream->Read(&buf[0], readLimit, &readBytes)) || readBytes < 20) return false;
    buf.resize(readBytes);

    // Verify EPS / PostScript header
    if (buf.rfind("%!PS", 0) != 0 && buf.find("%!PS") > 256) {
        // Not a recognizable PostScript file
        return false;
    }

    // Try reading BoundingBox or HiResBoundingBox
    float bbMinX = 1e9f, bbMinY = 1e9f, bbMaxX = -1e9f, bbMaxY = -1e9f;
    bool hasHeaderBB = false;
    {
        size_t bbPos = buf.find("%%HiResBoundingBox:");
        if (bbPos == std::string::npos) {
            bbPos = buf.find("%%BoundingBox:");
        }
        if (bbPos != std::string::npos) {
            size_t lineEnd = buf.find_first_of("\r\n", bbPos);
            std::string bbLine = buf.substr(bbPos, lineEnd == std::string::npos ? std::string::npos : lineEnd - bbPos);
            float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
            // Skip tag name
            const char* p = strchr(bbLine.c_str(), ':');
            if (p && sscanf_s(p + 1, "%f %f %f %f", &x0, &y0, &x1, &y1) == 4) {
                if (x1 > x0 && y1 > y0) {
                    bbMinX = x0;
                    bbMinY = y0;
                    bbMaxX = x1;
                    bbMaxY = y1;
                    hasHeaderBB = true;
                }
            }
        }
    }

    struct Pt2D {
        float x{0}, y{0};
    };
    enum CmdType { CMD_MOVE, CMD_LINE, CMD_CURVE, CMD_CLOSE };
    struct VectorCmd {
        CmdType type;
        Pt2D pts[3]; // 1 for MOVE/LINE, 3 for CURVE
    };

    std::vector<VectorCmd> commands;
    commands.reserve(1024);

    float scaleX = 1.0f;
    float scaleY = 1.0f;
    float calcMinX = 1e9f, calcMinY = 1e9f, calcMaxX = -1e9f, calcMaxY = -1e9f;

    auto UpdateCalcBounds = [&](float x, float y) {
        if (x < calcMinX) calcMinX = x;
        if (x > calcMaxX) calcMaxX = x;
        if (y < calcMinY) calcMinY = y;
        if (y > calcMaxY) calcMaxY = y;
    };

    // Fast tokenizer over buffer
    const char* ptr = buf.c_str();
    const char* end = ptr + buf.size();

    std::vector<float> numStack;
    numStack.reserve(16);

    while (ptr < end) {
        // Skip whitespace
        while (ptr < end && (*ptr == ' ' || *ptr == '\t' || *ptr == '\r' || *ptr == '\n' || *ptr == ',')) {
            ptr++;
        }
        if (ptr >= end) break;

        // Skip comments starting with '%'
        if (*ptr == '%') {
            while (ptr < end && *ptr != '\r' && *ptr != '\n') {
                ptr++;
            }
            continue;
        }

        // Check if number or operator
        if ((*ptr >= '0' && *ptr <= '9') || *ptr == '-' || *ptr == '+' || *ptr == '.') {
            char* nextPtr = nullptr;
            float val = strtof(ptr, &nextPtr);
            if (nextPtr != ptr) {
                numStack.push_back(val);
                ptr = nextPtr;
                continue;
            }
        }

        // Operator or identifier token
        const char* startTok = ptr;
        while (ptr < end && *ptr != ' ' && *ptr != '\t' && *ptr != '\r' && *ptr != '\n' && *ptr != '%' && *ptr != '/' &&
               *ptr != '{' && *ptr != '}' && *ptr != '[' && *ptr != ']') {
            ptr++;
        }
        size_t tokLen = ptr - startTok;
        if (tokLen == 0) {
            ptr++;
            continue;
        }

        std::string tok(startTok, tokLen);

        if (tok == "moveto" || tok == "m") {
            if (numStack.size() >= 2) {
                float y = numStack.back() * scaleY;
                numStack.pop_back();
                float x = numStack.back() * scaleX;
                numStack.pop_back();
                VectorCmd cmd{};
                cmd.type = CMD_MOVE;
                cmd.pts[0] = {x, y};
                commands.push_back(cmd);
                UpdateCalcBounds(x, y);
            }
            numStack.clear();
        } else if (tok == "lineto" || tok == "l") {
            if (numStack.size() >= 2) {
                float y = numStack.back() * scaleY;
                numStack.pop_back();
                float x = numStack.back() * scaleX;
                numStack.pop_back();
                VectorCmd cmd{};
                cmd.type = CMD_LINE;
                cmd.pts[0] = {x, y};
                commands.push_back(cmd);
                UpdateCalcBounds(x, y);
            }
            numStack.clear();
        } else if (tok == "curveto" || tok == "c") {
            if (numStack.size() >= 6) {
                float y3 = numStack.back() * scaleY;
                numStack.pop_back();
                float x3 = numStack.back() * scaleX;
                numStack.pop_back();
                float y2 = numStack.back() * scaleY;
                numStack.pop_back();
                float x2 = numStack.back() * scaleX;
                numStack.pop_back();
                float y1 = numStack.back() * scaleY;
                numStack.pop_back();
                float x1 = numStack.back() * scaleX;
                numStack.pop_back();
                VectorCmd cmd{};
                cmd.type = CMD_CURVE;
                cmd.pts[0] = {x1, y1};
                cmd.pts[1] = {x2, y2};
                cmd.pts[2] = {x3, y3};
                commands.push_back(cmd);
                UpdateCalcBounds(x1, y1);
                UpdateCalcBounds(x2, y2);
                UpdateCalcBounds(x3, y3);
            }
            numStack.clear();
        } else if (tok == "closepath" || tok == "cp") {
            VectorCmd cmd{};
            cmd.type = CMD_CLOSE;
            commands.push_back(cmd);
            numStack.clear();
        } else if (tok == "scale") {
            if (numStack.size() >= 2) {
                float sy = numStack.back();
                numStack.pop_back();
                float sx = numStack.back();
                numStack.pop_back();
                if (fabsf(sx) > 1e-6f && fabsf(sy) > 1e-6f) {
                    scaleX *= sx;
                    scaleY *= sy;
                }
            }
            numStack.clear();
        } else if (tok == "stroke" || tok == "fill" || tok == "eofill" || tok == "newpath") {
            // Path termination / stroke invocation
            numStack.clear();
        } else {
            // Other commands or macro definitions
            numStack.clear();
        }
    }

    if (commands.empty() || calcMinX >= calcMaxX || calcMinY >= calcMaxY) {
        return false;
    }

    // Determine final bounds
    float minX = calcMinX;
    float minY = calcMinY;
    float maxX = calcMaxX;
    float maxY = calcMaxY;

    if (hasHeaderBB && bbMaxX > bbMinX && bbMaxY > bbMinY) {
        // If header BB is roughly consistent with calculated bounds, use it for consistent margins
        minX = bbMinX;
        minY = bbMinY;
        maxX = bbMaxX;
        maxY = bbMaxY;
    }

    float boundsW = maxX - minX;
    float boundsH = maxY - minY;
    if (boundsW <= 0.001f) boundsW = 1.0f;
    if (boundsH <= 0.001f) boundsH = 1.0f;

    // Create 32bpp DIB Section
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = (LONG)width;
    bi.bmiHeader.biHeight = -(LONG)height; // Top-down
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HDC screenDC = GetDC(nullptr);
    HBITMAP hBmp = CreateDIBSection(screenDC, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screenDC);
    if (!hBmp || !bits) {
        if (hBmp) DeleteObject(hBmp);
        return false;
    }

    HDC memDC = CreateCompatibleDC(nullptr);
    if (!memDC) {
        DeleteObject(hBmp);
        return false;
    }
    HGDIOBJ oldBmp = SelectObject(memDC, hBmp);

    // Pure white CAD / vector blueprint background
    HBRUSH bgBrush = CreateSolidBrush(RGB(255, 255, 255));
    RECT rcCanvas = {0, 0, (LONG)width, (LONG)height};
    FillRect(memDC, &rcCanvas, bgBrush);
    DeleteObject(bgBrush);

    float marginX = (float)width * 0.06f;
    float marginY = (float)height * 0.06f;
    float availW = (std::max)(1.0f, (float)width - marginX * 2.0f);
    float availH = (std::max)(1.0f, (float)height - marginY * 2.0f);
    float scale = (std::min)(availW / boundsW, availH / boundsH);

    float cx = (minX + maxX) * 0.5f;
    float cy = (minY + maxY) * 0.5f;

    auto WorldToScreen = [&](float wx, float wy) -> POINT {
        float sx = (float)width * 0.5f + (wx - cx) * scale;
        float sy = (float)height * 0.5f - (wy - cy) * scale; // PostScript Y-up to Windows Y-down
        return POINT{(LONG)(sx + 0.5f), (LONG)(sy + 0.5f)};
    };

    // Vector line pen: Crisp solid black vector line on pure white canvas (matching DXF / CAD style)
    HPEN pen = CreatePen(PS_SOLID, 1, RGB(0, 0, 0));
    HGDIOBJ oldPen = SelectObject(memDC, pen);

    POINT curStartPt{};
    POINT curPt{};

    for (const auto& cmd : commands) {
        switch (cmd.type) {
        case CMD_MOVE: {
            curPt = WorldToScreen(cmd.pts[0].x, cmd.pts[0].y);
            curStartPt = curPt;
            MoveToEx(memDC, curPt.x, curPt.y, nullptr);
            break;
        }
        case CMD_LINE: {
            POINT p = WorldToScreen(cmd.pts[0].x, cmd.pts[0].y);
            LineTo(memDC, p.x, p.y);
            curPt = p;
            break;
        }
        case CMD_CURVE: {
            POINT bezPts[4];
            bezPts[0] = curPt;
            bezPts[1] = WorldToScreen(cmd.pts[0].x, cmd.pts[0].y);
            bezPts[2] = WorldToScreen(cmd.pts[1].x, cmd.pts[1].y);
            bezPts[3] = WorldToScreen(cmd.pts[2].x, cmd.pts[2].y);
            PolyBezierTo(memDC, &bezPts[1], 3);
            curPt = bezPts[3];
            break;
        }
        case CMD_CLOSE: {
            LineTo(memDC, curStartPt.x, curStartPt.y);
            curPt = curStartPt;
            break;
        }
        }
    }

    SelectObject(memDC, oldPen);
    DeleteObject(pen);

    SelectObject(memDC, oldBmp);
    DeleteDC(memDC);

    // Guarantee 100% opaque alpha for Windows Explorer thumbnails (WTSAT_ARGB)
    DWORD* px = static_cast<DWORD*>(bits);
    size_t totalPixels = (size_t)width * (size_t)height;
    for (size_t i = 0; i < totalPixels; ++i) {
        px[i] |= 0xFF000000;
    }

    *outBitmap = hBmp;
    return true;
}
static bool ExtractEpsRasterImage(IStream* stream, UINT reqWidth, UINT reqHeight, HBITMAP* outBitmap) {
    if (!stream || !outBitmap) return false;
    STATSTG stat{};
    if (FAILED(stream->Stat(&stat, STATFLAG_NONAME))) return false;
    ULONGLONG total = stat.cbSize.QuadPart;
    if (total < 100) return false;

    // Read file up to 32MB
    DWORD readLimit = (DWORD)(std::min<ULONGLONG>)(total, 32 * 1024 * 1024);
    std::string buf(readLimit, '\0');
    LARGE_INTEGER zero{};
    stream->Seek(zero, STREAM_SEEK_SET, nullptr);
    ULONG readBytes = 0;
    if (FAILED(stream->Read(&buf[0], readLimit, &readBytes)) || readBytes < 100) return false;
    buf.resize(readBytes);

    // 1. Check for ImageMagick / PostScript DisplayImage invocation
    // Syntax:
    // DisplayImage
    // <x> <y>          (translate)
    // <sx> <sy>        (scale)
    // <pointsize>
    // <cols> <rows>    (dimensions)
    // <class>          (0: DirectClass / RGB)
    // <compression>    (0: uncompressed hex)
    // <hex data...>
    size_t dispPos = 0;
    while ((dispPos = buf.find("DisplayImage", dispPos)) != std::string::npos) {
        // Ensure this is not the definition '/DisplayImage'
        size_t nextChar = dispPos + 12;
        while (nextChar < buf.size() &&
               (buf[nextChar] == ' ' || buf[nextChar] == '\t' || buf[nextChar] == '\r' || buf[nextChar] == '\n')) {
            nextChar++;
        }
        if (nextChar < buf.size() && buf[nextChar] != '{' && (dispPos == 0 || buf[dispPos - 1] != '/')) {
            // Found call site!
            // Split the 7 header lines from dispPos
            size_t cur = dispPos;
            std::vector<std::string> lines;
            lines.reserve(8);
            for (int i = 0; i < 7 && cur < buf.size(); ++i) {
                size_t nl = buf.find('\n', cur);
                if (nl == std::string::npos) nl = buf.size();
                size_t lineEnd = nl;
                if (lineEnd > cur && buf[lineEnd - 1] == '\r') lineEnd--;
                lines.push_back(buf.substr(cur, lineEnd - cur));
                cur = nl + 1;
            }

            if (lines.size() >= 7) {
                // lines[4] should contain <cols> <rows>
                int cols = 0, rows = 0;
                if (sscanf_s(lines[4].c_str(), "%d %d", &cols, &rows) == 2 && cols > 0 && rows > 0) {
                    int cls = 0;
                    int comp = 0;
                    sscanf_s(lines[5].c_str(), "%d", &cls);
                    sscanf_s(lines[6].c_str(), "%d", &comp);

                    if (cls == 0 && comp == 0) {
                        size_t expectedBytes = (size_t)cols * rows * 3;
                        std::vector<uint8_t> rgb;
                        rgb.reserve(expectedBytes);

                        auto HexVal = [](char c) -> int {
                            if (c >= '0' && c <= '9') return c - '0';
                            if (c >= 'a' && c <= 'f') return c - 'a' + 10;
                            if (c >= 'A' && c <= 'F') return c - 'A' + 10;
                            return -1;
                        };

                        int hi = -1;
                        for (size_t p = cur; p < buf.size() && rgb.size() < expectedBytes; ++p) {
                            char c = buf[p];
                            if (c == '%' || (c == 'e' && buf.compare(p, 3, "end") == 0)) {
                                break;
                            }
                            int v = HexVal(c);
                            if (v >= 0) {
                                if (hi < 0) {
                                    hi = v;
                                } else {
                                    rgb.push_back((uint8_t)((hi << 4) | v));
                                    hi = -1;
                                }
                            }
                        }

                        if (rgb.size() >= expectedBytes) {
                            // Scale down if larger than requested thumbnail size
                            int outW = cols;
                            int outH = rows;
                            if (reqWidth > 0 && reqHeight > 0 && ((UINT)cols > reqWidth || (UINT)rows > reqHeight)) {
                                float s = (std::min)((float)reqWidth / cols, (float)reqHeight / rows);
                                outW = (std::max)(1, (int)(cols * s));
                                outH = (std::max)(1, (int)(rows * s));
                            }

                            // Create 32bpp DIB bitmap
                            BITMAPINFO bi{};
                            bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                            bi.bmiHeader.biWidth = outW;
                            bi.bmiHeader.biHeight = -outH; // top-down
                            bi.bmiHeader.biPlanes = 1;
                            bi.bmiHeader.biBitCount = 32;
                            bi.bmiHeader.biCompression = BI_RGB;

                            void* bits = nullptr;
                            HDC screen = GetDC(nullptr);
                            HBITMAP bmp = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
                            ReleaseDC(nullptr, screen);

                            if (bmp && bits) {
                                uint32_t* dst = static_cast<uint32_t*>(bits);
                                for (int y = 0; y < outH; ++y) {
                                    int srcY = (int)((int64_t)y * rows / outH);
                                    if (srcY >= rows) srcY = rows - 1;
                                    for (int x = 0; x < outW; ++x) {
                                        int srcX = (int)((int64_t)x * cols / outW);
                                        if (srcX >= cols) srcX = cols - 1;
                                        size_t idx = ((size_t)srcY * cols + srcX) * 3;
                                        uint8_t r = rgb[idx + 0];
                                        uint8_t g = rgb[idx + 1];
                                        uint8_t b = rgb[idx + 2];
                                        dst[y * outW + x] = 0xFF000000 | (r << 16) | (g << 8) | b;
                                    }
                                }
                                *outBitmap = bmp;
                                return true;
                            }
                            if (bmp) DeleteObject(bmp);
                        }
                    }
                }
            }
        }
        dispPos += 12;
    }

    return false;
}

static HRESULT RenderMemoryImageToBitmap(const uint8_t* data, size_t size, UINT reqWidth, UINT reqHeight,
                                         HBITMAP* outBitmap) {
    if (!data || !size || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;

    IWICImagingFactory* factory = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
    if (FAILED(hr)) return hr;

    IWICStream* wicStream = nullptr;
    hr = factory->CreateStream(&wicStream);
    if (FAILED(hr)) {
        factory->Release();
        return hr;
    }

    hr = wicStream->InitializeFromMemory((BYTE*)data, (DWORD)size);
    if (FAILED(hr)) {
        wicStream->Release();
        factory->Release();
        return hr;
    }

    IWICBitmapDecoder* decoder = nullptr;
    hr = factory->CreateDecoderFromStream(wicStream, nullptr, WICDecodeMetadataCacheOnDemand, &decoder);
    if (FAILED(hr)) {
        wicStream->Release();
        factory->Release();
        return hr;
    }

    IWICBitmapFrameDecode* frame = nullptr;
    hr = decoder->GetFrame(0, &frame);
    if (FAILED(hr)) {
        decoder->Release();
        wicStream->Release();
        factory->Release();
        return hr;
    }

    UINT origW = 0, origH = 0;
    frame->GetSize(&origW, &origH);
    if (!origW || !origH) {
        frame->Release();
        decoder->Release();
        wicStream->Release();
        factory->Release();
        return E_FAIL;
    }

    IWICBitmapSource* source = frame;
    source->AddRef();

    IWICBitmapScaler* scaler = nullptr;
    if (reqWidth > 0 && reqHeight > 0 && (origW > reqWidth || origH > reqHeight)) {
        float scale = (std::min)((float)reqWidth / origW, (float)reqHeight / origH);
        UINT targetW = (std::max)(1U, (UINT)(origW * scale));
        UINT targetH = (std::max)(1U, (UINT)(origH * scale));

        if (SUCCEEDED(factory->CreateBitmapScaler(&scaler))) {
            if (SUCCEEDED(scaler->Initialize(source, targetW, targetH, WICBitmapInterpolationModeFant))) {
                source->Release();
                source = scaler;
                source->AddRef();
            }
            scaler->Release();
        }
    }

    IWICFormatConverter* converter = nullptr;
    hr = factory->CreateFormatConverter(&converter);
    if (FAILED(hr)) {
        source->Release();
        frame->Release();
        decoder->Release();
        wicStream->Release();
        factory->Release();
        return hr;
    }

    hr = converter->Initialize(source, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0.0,
                               WICBitmapPaletteTypeCustom);
    if (FAILED(hr)) {
        converter->Release();
        source->Release();
        frame->Release();
        decoder->Release();
        wicStream->Release();
        factory->Release();
        return hr;
    }

    UINT finalW = 0, finalH = 0;
    converter->GetSize(&finalW, &finalH);

    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = (LONG)finalW;
    bi.bmiHeader.biHeight = -(LONG)finalH;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HDC screen = GetDC(nullptr);
    HBITMAP bmp = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screen);

    if (!bmp || !bits) {
        if (bmp) DeleteObject(bmp);
        converter->Release();
        source->Release();
        frame->Release();
        decoder->Release();
        wicStream->Release();
        factory->Release();
        return E_FAIL;
    }

    hr = converter->CopyPixels(nullptr, finalW * 4, finalW * finalH * 4, static_cast<BYTE*>(bits));

    converter->Release();
    source->Release();
    frame->Release();
    decoder->Release();
    wicStream->Release();
    factory->Release();

    if (FAILED(hr)) {
        DeleteObject(bmp);
        return hr;
    }

    // Ensure all alpha channel bytes are 0xFF (fully opaque)
    if (bits && finalW > 0 && finalH > 0) {
        uint32_t* pPixels = static_cast<uint32_t*>(bits);
        size_t count = (size_t)finalW * finalH;
        for (size_t i = 0; i < count; ++i) {
            pPixels[i] |= 0xFF000000;
        }
    }

    *outBitmap = bmp;
    return S_OK;
}

static HRESULT RenderBitmapToWindowInternal(HBITMAP bitmap, HWND hwnd, COLORREF bgColor = RGB(32, 32, 32)) {
    if (!bitmap || !IsWindow(hwnd)) return E_INVALIDARG;

    RECT rc{};
    GetClientRect(hwnd, &rc);
    int width = (std::max)(1L, rc.right - rc.left);
    int height = (std::max)(1L, rc.bottom - rc.top);

    HDC windowDc = GetDC(hwnd);
    HDC memoryDc = CreateCompatibleDC(windowDc);
    HGDIOBJ old = SelectObject(memoryDc, bitmap);

    BITMAP bm{};
    GetObjectW(bitmap, sizeof(bm), &bm);

    HBRUSH bgBrush = CreateSolidBrush(bgColor);
    FillRect(windowDc, &rc, bgBrush);
    DeleteObject(bgBrush);

    if (bm.bmWidth > 0 && bm.bmHeight > 0) {
        const int kPadX = 30;
        int availW = (std::max)(1, width - (kPadX * 2));
        int availH = (std::max)(1, height);

        float scale = (std::min)((float)availW / bm.bmWidth, (float)availH / bm.bmHeight);
        int destW = (int)(bm.bmWidth * scale);
        int destH = (int)(bm.bmHeight * scale);
        int destX = kPadX + (availW - destW) / 2;
        int destY = (availH - destH) / 2;

        SetStretchBltMode(windowDc, HALFTONE);
        StretchBlt(windowDc, destX, destY, destW, destH, memoryDc, 0, 0, bm.bmWidth, bm.bmHeight, SRCCOPY);
    }

    SelectObject(memoryDc, old);
    DeleteDC(memoryDc);
    ReleaseDC(hwnd, windowDc);
    return S_OK;
}

} // namespace

// --- EPS Implementation ---

HRESULT RenderEpsStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!stream || !outBitmap) return E_INVALIDARG;
    std::vector<uint8_t> imgBytes;
    if (ExtractEpsTiffThumbnail(stream, imgBytes)) {
        return RenderMemoryImageToBitmap(imgBytes.data(), imgBytes.size(), width, height, outBitmap);
    }
    if (ExtractXmpThumbnail(stream, imgBytes)) {
        return RenderMemoryImageToBitmap(imgBytes.data(), imgBytes.size(), width, height, outBitmap);
    }
    if (ExtractEpsRasterImage(stream, width, height, outBitmap)) {
        return S_OK;
    }
    if (RenderEpsVectorStream(stream, width, height, outBitmap)) {
        return S_OK;
    }
    return E_FAIL;
}

HRESULT RenderEpsToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!filePath || !outBitmap) return E_INVALIDARG;
    IStream* stream = nullptr;
    HRESULT hr = SHCreateStreamOnFileEx(filePath, STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL, FALSE,
                                        nullptr, &stream);
    if (FAILED(hr)) return hr;
    hr = RenderEpsStreamToBitmap(stream, width, height, outBitmap);
    stream->Release();
    return hr;
}

HRESULT RenderEpsStreamToWindow(IStream* stream, HWND hwnd) {
    if (!stream || !IsWindow(hwnd)) return E_INVALIDARG;
    RECT rc{};
    GetClientRect(hwnd, &rc);
    UINT width = (UINT)(std::max)(1L, rc.right - rc.left);
    UINT height = (UINT)(std::max)(1L, rc.bottom - rc.top);

    HBITMAP bmp = nullptr;
    HRESULT hr = RenderEpsStreamToBitmap(stream, width, height, &bmp);
    if (FAILED(hr)) return hr;

    hr = RenderBitmapToWindowInternal(bmp, hwnd, RGB(255, 255, 255));
    DeleteObject(bmp);
    return hr;
}

HRESULT RenderEpsToWindow(const wchar_t* filePath, HWND hwnd) {
    if (!filePath || !IsWindow(hwnd)) return E_INVALIDARG;
    IStream* stream = nullptr;
    HRESULT hr = SHCreateStreamOnFileEx(filePath, STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL, FALSE,
                                        nullptr, &stream);
    if (FAILED(hr)) return hr;
    hr = RenderEpsStreamToWindow(stream, hwnd);
    stream->Release();
    return hr;
}

// --- AI Implementation ---

HRESULT RenderAiStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!stream || !outBitmap) return E_INVALIDARG;
    std::vector<uint8_t> imgBytes;
    if (!ExtractXmpThumbnail(stream, imgBytes)) {
        if (!ExtractEpsTiffThumbnail(stream, imgBytes)) {
            return E_FAIL;
        }
    }
    return RenderMemoryImageToBitmap(imgBytes.data(), imgBytes.size(), width, height, outBitmap);
}

HRESULT RenderAiToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!filePath || !outBitmap) return E_INVALIDARG;
    IStream* stream = nullptr;
    HRESULT hr = SHCreateStreamOnFileEx(filePath, STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL, FALSE,
                                        nullptr, &stream);
    if (FAILED(hr)) return hr;
    hr = RenderAiStreamToBitmap(stream, width, height, outBitmap);
    stream->Release();
    return hr;
}

HRESULT RenderAiStreamToWindow(IStream* stream, HWND hwnd) {
    if (!stream || !IsWindow(hwnd)) return E_INVALIDARG;
    RECT rc{};
    GetClientRect(hwnd, &rc);
    UINT width = (UINT)(std::max)(1L, rc.right - rc.left);
    UINT height = (UINT)(std::max)(1L, rc.bottom - rc.top);

    HBITMAP bmp = nullptr;
    HRESULT hr = RenderAiStreamToBitmap(stream, width, height, &bmp);
    if (FAILED(hr)) return hr;

    hr = RenderBitmapToWindowInternal(bmp, hwnd);
    DeleteObject(bmp);
    return hr;
}

HRESULT RenderAiToWindow(const wchar_t* filePath, HWND hwnd) {
    if (!filePath || !IsWindow(hwnd)) return E_INVALIDARG;
    IStream* stream = nullptr;
    HRESULT hr = SHCreateStreamOnFileEx(filePath, STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL, FALSE,
                                        nullptr, &stream);
    if (FAILED(hr)) return hr;
    hr = RenderAiStreamToWindow(stream, hwnd);
    stream->Release();
    return hr;
}
