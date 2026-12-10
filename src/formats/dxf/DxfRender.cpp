// SPDX-License-Identifier: MIT
// DxfRender.cpp: ShellThumbs thumbnail and preview renderer for dxf formats.
#include "DxfRender.h"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <vector>
#include <string>
#include <algorithm>
#include <cmath>

#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")

namespace {

struct Point2D {
    float x{0}, y{0};
};

struct DxfEntity {
    enum Type { LINE_ENT, POLY_ENT, CIRCLE_ENT, ARC_ENT, ELLIPSE_ENT, SPLINE_ENT } type;
    std::vector<Point2D> pts;
    bool closed{false};
    float radius{0};
    float startAngle{0}, endAngle{0};
    Point2D majorAxis{0, 0};
    float axisRatio{1.0f};
    int colorCode{0}; // 0 = ByLayer / default
};

static COLORREF GetAciColorRef(int aci) {
    switch (aci) {
    case 1:
        return RGB(215, 45, 45); // Red
    case 2:
        return RGB(205, 145, 15); // Amber Gold
    case 3:
        return RGB(35, 155, 65); // Green
    case 4:
        return RGB(0, 140, 200); // Cyan
    case 5:
        return RGB(0, 0, 0); // Black vector for CAD/CAM
    case 6:
        return RGB(180, 50, 180); // Magenta
    case 7:
        return RGB(0, 0, 0); // Standard black on white CAD paper
    case 8:
        return RGB(90, 105, 125); // Slate Gray
    case 9:
        return RGB(150, 165, 185); // Light Gray
    default:
        if (aci >= 10 && aci <= 255) {
            int hue = ((aci - 10) / 10) * 15;
            float h = (float)hue / 60.0f;
            float c = 0.85f;
            float x = c * (1.0f - fabsf(fmodf(h, 2.0f) - 1.0f));
            float r = 0, g = 0, b = 0;
            if (h < 1.0f) {
                r = c;
                g = x;
            } else if (h < 2.0f) {
                r = x;
                g = c;
            } else if (h < 3.0f) {
                g = c;
                b = x;
            } else if (h < 4.0f) {
                g = x;
                b = c;
            } else if (h < 5.0f) {
                r = x;
                b = c;
            } else {
                r = c;
                b = x;
            }
            return RGB((BYTE)(r * 255), (BYTE)(g * 255), (BYTE)(b * 255));
        }
        return RGB(0, 0, 0); // Default black vector
    }
}

static void TrimString(std::string& s) {
    while (!s.empty() && (s.back() == '\r' || s.back() == '\n' || s.back() == ' ' || s.back() == '\t'))
        s.pop_back();
    size_t start = 0;
    while (start < s.size() && (s[start] == ' ' || s[start] == '\t'))
        ++start;
    if (start > 0) s.erase(0, start);
}

static bool ParseDxfBuffer(const char* pData, size_t fileSize, std::vector<DxfEntity>& outEntities, float& minX,
                           float& minY, float& maxX, float& maxY) {
    if (!pData || fileSize == 0) return false;

    minX = 1e9f;
    minY = 1e9f;
    maxX = -1e9f;
    maxY = -1e9f;
    auto UpdateBounds = [&](float x, float y) {
        if (x < minX) minX = x;
        if (x > maxX) maxX = x;
        if (y < minY) minY = y;
        if (y > maxY) maxY = y;
    };

    const char* ptr = pData;
    const char* end = pData + fileSize;

    auto ReadNextLine = [&](std::string& line) -> bool {
        if (ptr >= end) return false;
        const char* startLine = ptr;
        while (ptr < end && *ptr != '\n' && *ptr != '\r')
            ++ptr;
        line.assign(startLine, ptr - startLine);
        while (ptr < end && (*ptr == '\n' || *ptr == '\r'))
            ++ptr;
        TrimString(line);
        return true;
    };

    std::string codeStr, valStr;
    bool inEntities = false;

    enum ParseState {
        STATE_NONE,
        STATE_LINE,
        STATE_POLYLINE,
        STATE_LWPOLY,
        STATE_CIRCLE,
        STATE_ARC,
        STATE_ELLIPSE,
        STATE_SPLINE
    };
    ParseState state = STATE_NONE;
    DxfEntity curEnt;
    Point2D curPt{};

    const float PI_F = 3.14159265358979323846f;

    auto FinishEntity = [&]() {
        if (state == STATE_LINE && curEnt.pts.size() >= 2) {
            UpdateBounds(curEnt.pts[0].x, curEnt.pts[0].y);
            UpdateBounds(curEnt.pts[1].x, curEnt.pts[1].y);
            outEntities.push_back(curEnt);
        } else if ((state == STATE_POLYLINE || state == STATE_LWPOLY || state == STATE_SPLINE) &&
                   curEnt.pts.size() >= 2) {
            for (const auto& p : curEnt.pts)
                UpdateBounds(p.x, p.y);
            outEntities.push_back(curEnt);
        } else if (state == STATE_CIRCLE || state == STATE_ARC) {
            if (!curEnt.pts.empty()) {
                UpdateBounds(curEnt.pts[0].x - curEnt.radius, curEnt.pts[0].y - curEnt.radius);
                UpdateBounds(curEnt.pts[0].x + curEnt.radius, curEnt.pts[0].y + curEnt.radius);
                outEntities.push_back(curEnt);
            }
        } else if (state == STATE_ELLIPSE && !curEnt.pts.empty()) {
            float a = sqrtf(curEnt.majorAxis.x * curEnt.majorAxis.x + curEnt.majorAxis.y * curEnt.majorAxis.y);
            if (a > 1e-4f) {
                // Approximate ellipse as polyline of 24 points
                float b = a * curEnt.axisRatio;
                float angle = atan2f(curEnt.majorAxis.y, curEnt.majorAxis.x);
                float sa = curEnt.startAngle;
                float ea = curEnt.endAngle;
                if (fabsf(ea - sa) < 1e-4f) ea = sa + 2.0f * PI_F;
                float sweep = ea - sa;
                if (sweep < 0.0f) sweep += 2.0f * PI_F;

                int steps = 24;
                for (int i = 0; i <= steps; ++i) {
                    float t = sa + sweep * ((float)i / (float)steps);
                    float lx = a * cosf(t);
                    float ly = b * sinf(t);
                    float rx = curEnt.pts[0].x + lx * cosf(angle) - ly * sinf(angle);
                    float ry = curEnt.pts[0].y + lx * sinf(angle) + ly * cosf(angle);
                    UpdateBounds(rx, ry);
                    curEnt.pts.push_back({rx, ry});
                }
                outEntities.push_back(curEnt);
            }
        }
        curEnt = DxfEntity{};
        state = STATE_NONE;
    };

    while (ReadNextLine(codeStr) && ReadNextLine(valStr)) {
        int code = atoi(codeStr.c_str());
        if (code == 0) {
            if (_stricmp(valStr.c_str(), "SECTION") == 0) {
            } else if (_stricmp(valStr.c_str(), "ENDSEC") == 0) {
                FinishEntity();
                inEntities = false;
            } else if (_stricmp(valStr.c_str(), "EOF") == 0) {
                FinishEntity();
                break;
            } else if (_stricmp(valStr.c_str(), "VERTEX") == 0) {
                // vertex of current polyline
            } else if (_stricmp(valStr.c_str(), "SEQEND") == 0) {
                if (state == STATE_POLYLINE) {
                    FinishEntity();
                }
            } else if (inEntities) {
                FinishEntity();
                if (_stricmp(valStr.c_str(), "LINE") == 0) {
                    state = STATE_LINE;
                    curEnt.type = DxfEntity::LINE_ENT;
                    curEnt.pts.resize(2);
                } else if (_stricmp(valStr.c_str(), "POLYLINE") == 0) {
                    state = STATE_POLYLINE;
                    curEnt.type = DxfEntity::POLY_ENT;
                } else if (_stricmp(valStr.c_str(), "LWPOLYLINE") == 0) {
                    state = STATE_LWPOLY;
                    curEnt.type = DxfEntity::POLY_ENT;
                } else if (_stricmp(valStr.c_str(), "CIRCLE") == 0) {
                    state = STATE_CIRCLE;
                    curEnt.type = DxfEntity::CIRCLE_ENT;
                    curEnt.pts.resize(1);
                } else if (_stricmp(valStr.c_str(), "ARC") == 0) {
                    state = STATE_ARC;
                    curEnt.type = DxfEntity::ARC_ENT;
                    curEnt.pts.resize(1);
                } else if (_stricmp(valStr.c_str(), "ELLIPSE") == 0) {
                    state = STATE_ELLIPSE;
                    curEnt.type = DxfEntity::ELLIPSE_ENT;
                    curEnt.pts.resize(1);
                } else if (_stricmp(valStr.c_str(), "SPLINE") == 0) {
                    state = STATE_SPLINE;
                    curEnt.type = DxfEntity::SPLINE_ENT;
                }
            }
        } else if (code == 2 && _stricmp(valStr.c_str(), "ENTITIES") == 0) {
            inEntities = true;
        } else if (inEntities) {
            float fVal = (float)atof(valStr.c_str());
            int iVal = atoi(valStr.c_str());

            if (code == 62) {
                curEnt.colorCode = iVal;
            }

            if (state == STATE_LINE) {
                if (code == 10)
                    curEnt.pts[0].x = fVal;
                else if (code == 20)
                    curEnt.pts[0].y = fVal;
                else if (code == 11)
                    curEnt.pts[1].x = fVal;
                else if (code == 21)
                    curEnt.pts[1].y = fVal;
            } else if (state == STATE_POLYLINE || state == STATE_LWPOLY || state == STATE_SPLINE) {
                if (code == 70) {
                    if (iVal & 1) curEnt.closed = true;
                } else if (code == 10) {
                    curPt.x = fVal;
                } else if (code == 20) {
                    curPt.y = fVal;
                    curEnt.pts.push_back(curPt);
                }
            } else if (state == STATE_CIRCLE || state == STATE_ARC) {
                if (code == 10)
                    curEnt.pts[0].x = fVal;
                else if (code == 20)
                    curEnt.pts[0].y = fVal;
                else if (code == 40)
                    curEnt.radius = fVal;
                else if (code == 50)
                    curEnt.startAngle = fVal;
                else if (code == 51)
                    curEnt.endAngle = fVal;
            } else if (state == STATE_ELLIPSE) {
                if (code == 10)
                    curEnt.pts[0].x = fVal;
                else if (code == 20)
                    curEnt.pts[0].y = fVal;
                else if (code == 11)
                    curEnt.majorAxis.x = fVal;
                else if (code == 21)
                    curEnt.majorAxis.y = fVal;
                else if (code == 40)
                    curEnt.axisRatio = fVal;
                else if (code == 41)
                    curEnt.startAngle = fVal;
                else if (code == 42)
                    curEnt.endAngle = fVal;
            }
        }
    }

    FinishEntity();
    return !outEntities.empty();
}

static bool LoadDxfFile(LPCWSTR path, std::vector<DxfEntity>& outEntities, float& minX, float& minY, float& maxX,
                        float& maxY) {
    HANDLE hFile =
        CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return false;

    DWORD fileSize = GetFileSize(hFile, nullptr);
    if (fileSize == 0 || fileSize == INVALID_FILE_SIZE) {
        CloseHandle(hFile);
        return false;
    }

    HANDLE hMap = CreateFileMappingW(hFile, nullptr, PAGE_READONLY, 0, 0, nullptr);
    if (!hMap) {
        CloseHandle(hFile);
        return false;
    }
    const char* pData = (const char*)MapViewOfFile(hMap, FILE_MAP_READ, 0, 0, 0);
    if (!pData) {
        CloseHandle(hMap);
        CloseHandle(hFile);
        return false;
    }

    bool ok = ParseDxfBuffer(pData, fileSize, outEntities, minX, minY, maxX, maxY);

    UnmapViewOfFile(pData);
    CloseHandle(hMap);
    CloseHandle(hFile);
    return ok;
}

static bool LoadDxfStream(IStream* stream, std::vector<DxfEntity>& outEntities, float& minX, float& minY, float& maxX,
                          float& maxY) {
    if (!stream) return false;
    STATSTG stat{};
    if (FAILED(stream->Stat(&stat, STATFLAG_NONAME))) return false;
    size_t sz = (size_t)stat.cbSize.QuadPart;
    if (sz == 0 || sz > 100 * 1024 * 1024) return false;

    std::vector<char> buf(sz);
    LARGE_INTEGER zero{};
    stream->Seek(zero, STREAM_SEEK_SET, nullptr);

    size_t totalRead = 0;
    while (totalRead < sz) {
        ULONG read = 0;
        HRESULT hr = stream->Read(buf.data() + totalRead, (ULONG)(sz - totalRead), &read);
        if (FAILED(hr) || read == 0) break;
        totalRead += read;
    }
    if (totalRead == 0) return false;

    return ParseDxfBuffer(buf.data(), totalRead, outEntities, minX, minY, maxX, maxY);
}

static HRESULT RenderEntitiesToBitmap(const std::vector<DxfEntity>& entities, float minX, float minY, float maxX,
                                      float maxY, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!outBitmap || width == 0 || height == 0) return E_INVALIDARG;
    *outBitmap = nullptr;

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
    ReleaseDC(nullptr, screenDC);
    if (!hBmp || !bits) {
        if (hBmp) DeleteObject(hBmp);
        return E_FAIL;
    }

    HDC memDC = CreateCompatibleDC(nullptr);
    if (!memDC) {
        DeleteObject(hBmp);
        return E_FAIL;
    }
    HGDIOBJ oldBmp = SelectObject(memDC, hBmp);

    // Pure white CAD blueprint background
    HBRUSH bgBrush = CreateSolidBrush(RGB(255, 255, 255));
    RECT rc = {0, 0, (LONG)width, (LONG)height};
    FillRect(memDC, &rc, bgBrush);
    DeleteObject(bgBrush);

    float boundsW = maxX - minX;
    float boundsH = maxY - minY;
    if (boundsW <= 0.001f) boundsW = 1.0f;
    if (boundsH <= 0.001f) boundsH = 1.0f;

    float margin = (float)width * 0.05f; // 5% padding
    float availW = (float)width - margin * 2.0f;
    float availH = (float)height - margin * 2.0f;
    float scale = (std::min)(availW / boundsW, availH / boundsH);

    float cx = (minX + maxX) * 0.5f;
    float cy = (minY + maxY) * 0.5f;

    auto WorldToScreen = [&](const Point2D& p) -> POINT {
        float sx = (float)width * 0.5f + (p.x - cx) * scale;
        float sy = (float)height * 0.5f - (p.y - cy) * scale; // Flip Y for CAD
        return POINT{(LONG)(sx + 0.5f), (LONG)(sy + 0.5f)};
    };

    HPEN curPen = nullptr;
    COLORREF lastColor = CLR_INVALID;

    for (const auto& ent : entities) {
        COLORREF entColor = GetAciColorRef(ent.colorCode);
        if (entColor != lastColor || !curPen) {
            if (curPen) {
                SelectObject(memDC, GetStockObject(BLACK_PEN));
                DeleteObject(curPen);
            }
            curPen = CreatePen(PS_SOLID, 1, entColor);
            SelectObject(memDC, curPen);
            lastColor = entColor;
        }

        if (ent.type == DxfEntity::LINE_ENT && ent.pts.size() >= 2) {
            POINT p1 = WorldToScreen(ent.pts[0]);
            POINT p2 = WorldToScreen(ent.pts[1]);
            MoveToEx(memDC, p1.x, p1.y, nullptr);
            LineTo(memDC, p2.x, p2.y);
        } else if ((ent.type == DxfEntity::POLY_ENT || ent.type == DxfEntity::SPLINE_ENT) && ent.pts.size() >= 2) {
            std::vector<POINT> spts;
            spts.reserve(ent.pts.size() + (ent.closed ? 1 : 0));
            for (const auto& pt : ent.pts) {
                spts.push_back(WorldToScreen(pt));
            }
            if (ent.closed && !spts.empty()) {
                spts.push_back(spts.front());
            }
            Polyline(memDC, spts.data(), (int)spts.size());
        } else if (ent.type == DxfEntity::CIRCLE_ENT && !ent.pts.empty()) {
            POINT c = WorldToScreen(ent.pts[0]);
            LONG r = (LONG)(ent.radius * scale + 0.5f);
            if (r < 1) r = 1;
            HGDIOBJ oldBrush = SelectObject(memDC, GetStockObject(NULL_BRUSH));
            Ellipse(memDC, c.x - r, c.y - r, c.x + r, c.y + r);
            SelectObject(memDC, oldBrush);
        } else if (ent.type == DxfEntity::ARC_ENT && !ent.pts.empty()) {
            float sa = ent.startAngle * (3.1415926535f / 180.0f);
            float ea = ent.endAngle * (3.1415926535f / 180.0f);
            float sweep = ea - sa;
            if (sweep < 0.0f) sweep += 2.0f * 3.1415926535f;
            int segments = (std::max)(8, (int)(sweep * 16.0f));
            std::vector<POINT> arcPts;
            arcPts.reserve(segments + 1);
            for (int s = 0; s <= segments; ++s) {
                float theta = sa + sweep * ((float)s / (float)segments);
                float px = ent.pts[0].x + ent.radius * cosf(theta);
                float py = ent.pts[0].y + ent.radius * sinf(theta);
                arcPts.push_back(WorldToScreen(Point2D{px, py}));
            }
            Polyline(memDC, arcPts.data(), (int)arcPts.size());
        } else if (ent.type == DxfEntity::ELLIPSE_ENT && ent.pts.size() >= 2) {
            std::vector<POINT> spts;
            spts.reserve(ent.pts.size());
            for (size_t i = 1; i < ent.pts.size(); ++i) {
                spts.push_back(WorldToScreen(ent.pts[i]));
            }
            if (spts.size() >= 2) {
                Polyline(memDC, spts.data(), (int)spts.size());
            }
        }
    }

    if (curPen) {
        SelectObject(memDC, GetStockObject(BLACK_PEN));
        DeleteObject(curPen);
    }

    SelectObject(memDC, oldBmp);
    DeleteDC(memDC);

    // Guarantee 100% opaque alpha for Windows Explorer thumbnails (WTSAT_ARGB)
    DWORD* px = (DWORD*)bits;
    size_t totalPixels = (size_t)width * (size_t)height;
    for (size_t i = 0; i < totalPixels; ++i) {
        px[i] |= 0xFF000000;
    }

    *outBitmap = hBmp;
    return S_OK;
}

} // namespace

HRESULT RenderDxfToBitmap(LPCWSTR filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    std::vector<DxfEntity> entities;
    float minX, minY, maxX, maxY;
    if (!LoadDxfFile(filePath, entities, minX, minY, maxX, maxY)) return E_FAIL;
    return RenderEntitiesToBitmap(entities, minX, minY, maxX, maxY, width, height, outBitmap);
}

HRESULT RenderDxfStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    std::vector<DxfEntity> entities;
    float minX, minY, maxX, maxY;
    if (!LoadDxfStream(stream, entities, minX, minY, maxX, maxY)) return E_FAIL;
    return RenderEntitiesToBitmap(entities, minX, minY, maxX, maxY, width, height, outBitmap);
}

HRESULT RenderDxfToWindow(LPCWSTR filePath, HWND hwnd) {
    if (!filePath || !IsWindow(hwnd)) return E_INVALIDARG;
    RECT rc{};
    GetClientRect(hwnd, &rc);
    UINT width = (UINT)(std::max)(1L, rc.right - rc.left);
    UINT height = (UINT)(std::max)(1L, rc.bottom - rc.top);

    HBITMAP bitmap = nullptr;
    HRESULT hr = RenderDxfToBitmap(filePath, width, height, &bitmap);
    if (FAILED(hr)) return hr;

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

HRESULT RenderDxfStreamToWindow(IStream* stream, HWND hwnd) {
    if (!stream || !IsWindow(hwnd)) return E_INVALIDARG;
    RECT rc{};
    GetClientRect(hwnd, &rc);
    UINT width = (UINT)(std::max)(1L, rc.right - rc.left);
    UINT height = (UINT)(std::max)(1L, rc.bottom - rc.top);

    HBITMAP bitmap = nullptr;
    HRESULT hr = RenderDxfStreamToBitmap(stream, width, height, &bitmap);
    if (FAILED(hr)) return hr;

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
