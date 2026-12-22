// SPDX-License-Identifier: MIT
// ZipDocRender.cpp: ShellThumbs thumbnail and preview renderer for zipdoc formats.
#include "ZipDocRender.h"
#include "../../common/ZipExtractor.h"
#include <gdiplus.h>
#include <vector>
#include <string>
#include <algorithm>

#pragma comment(lib, "gdiplus.lib")

using namespace Gdiplus;

namespace ShellThumbs {

namespace {

// GDI+ RAII manager
struct GdiplusScope {
    ULONG_PTR token;
    GdiplusScope() {
        GdiplusStartupInput si;
        GdiplusStartup(&token, &si, nullptr);
    }
    ~GdiplusScope() { GdiplusShutdown(token); }
};

static GdiplusScope& GetGdiplus() {
    static GdiplusScope scope;
    return scope;
}

// Convert EMF bytes to HBITMAP using GDI+
HRESULT RenderEmfToBitmap(const uint8_t* data, size_t size, UINT reqWidth, UINT reqHeight, HBITMAP* outBitmap) {
    if (!data || !size || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;
    GetGdiplus();

    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, size);
    if (!hMem) return E_OUTOFMEMORY;
    void* pMem = GlobalLock(hMem);
    if (!pMem) {
        GlobalFree(hMem);
        return E_FAIL;
    }
    memcpy(pMem, data, size);
    GlobalUnlock(hMem);

    IStream* pStream = nullptr;
    if (FAILED(CreateStreamOnHGlobal(hMem, TRUE, &pStream))) {
        GlobalFree(hMem);
        return E_FAIL;
    }

    Metafile metafile(pStream);
    pStream->Release();

    if (metafile.GetLastStatus() != Ok) return E_FAIL;

    UINT origW = metafile.GetWidth();
    UINT origH = metafile.GetHeight();
    if (origW == 0 || origH == 0) {
        origW = 800;
        origH = 600;
    }

    UINT targetW = reqWidth > 0 ? reqWidth : origW;
    UINT targetH = reqHeight > 0 ? reqHeight : origH;

    float scale = (std::min)((float)targetW / origW, (float)targetH / origH);
    UINT drawW = (std::max)(1U, (UINT)(origW * scale));
    UINT drawH = (std::max)(1U, (UINT)(origH * scale));

    Bitmap bmp(drawW, drawH, PixelFormat32bppARGB);
    Graphics g(&bmp);
    g.SetSmoothingMode(SmoothingModeHighQuality);
    g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
    g.Clear(Color(255, 255, 255, 255)); // Crisp white background for EMF documents
    g.DrawImage(&metafile, 0, 0, (INT)drawW, (INT)drawH);

    HBITMAP hBmp = nullptr;
    Color bg(255, 255, 255);
    if (bmp.GetHBITMAP(bg, &hBmp) == Ok && hBmp) {
        *outBitmap = hBmp;
        return S_OK;
    }
    return E_FAIL;
}

bool ExtractZipDocImage(const uint8_t* p, size_t size, std::vector<uint8_t>& outImage, bool& isEmf) {
    isEmf = false;
    if (!p || size < 16) return false;

    // Direct check for Tilt Brush (.tilt) prefix: starts with "tilT" followed by PK header
    const uint8_t* zipData = p;
    size_t zipSize = size;
    if (size >= 20 && memcmp(p, "tilT", 4) == 0) {
        if (memcmp(p + 16, "PK", 2) == 0) {
            zipData = p + 16;
            zipSize = size - 16;
        }
    }

    std::vector<ZipEntry> entries;
    if (!ReadZipCentralDirectory(zipData, zipSize, entries)) {
        // Fallback: Scan for embedded PNG directly if ZIP directory is missing or malformed
        static const uint8_t pngSig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
        for (size_t i = 0; i + 8 <= size && i < 128 * 1024; ++i) {
            if (memcmp(&p[i], pngSig, 8) == 0) {
                for (size_t j = i + 8; j + 12 <= size; ++j) {
                    if (memcmp(&p[j + 4], "IEND", 4) == 0) {
                        outImage.assign(&p[i], &p[j + 12]);
                        return true;
                    }
                }
            }
        }
        return false;
    }

    // Ordered list of preferred thumbnail paths across all ZIP-based office/design formats
    static const char* const kPreferredPaths[] = {
        "cover/thumb.fsthumb",      // Wondershare Filmora (.wfp)
        "thumb.fsthumb",            // Wondershare Filmora (.wfp)
        "thumbnails/thumbnail.png", // OpenDocument (.odt, .ods, .odp, .odg, .ott, .ots, .otp, .otg), OpenRaster (.ora),
                                    // XMind
        "thumbnail.png",            // Figma (.fig), Tilt Brush (.tilt), Substance (.sbsar), XD
        "docprops/thumbnail.jpeg",  // Office OpenXML (.docx, .xlsx, .pptx, .dotx, .xltx, .potx)
        "docprops/thumbnail.jpg",
        "docprops/thumbnail.emf",  // Visio (.vsdx)
        "previews/preview.png",    // Sketch (.sketch)
        "preview.png",             // Adobe XD (.xd), Figma, etc.
        "quicklook/thumbnail.jpg", // Apple iWork (.pages, .numbers, .key)
        "quicklook/preview.jpg",
        "quicklook/thumbnail.png",
        "image100.lxfml.png",     // LEGO Digital Designer (.lxf)
        "metadata/thumbnail.png", // XPS / OpenXPS (.xps, .oxps), Ultimaker (.ufp)
    };

    const ZipEntry* matchedEntry = nullptr;

    // 1. Direct match on preferred paths
    for (const char* path : kPreferredPaths) {
        for (const auto& entry : entries) {
            std::string lowerName = entry.name;
            for (char& c : lowerName)
                c = (char)tolower((unsigned char)c);
            if (lowerName == path || (lowerName.size() > strlen(path) && lowerName.ends_with(path))) {
                matchedEntry = &entry;
                break;
            }
        }
        if (matchedEntry) break;
    }

    // 2. Pattern search for SLA/MakerBot and other nested thumbnails
    if (!matchedEntry) {
        for (const auto& entry : entries) {
            std::string lower = entry.name;
            for (char& c : lower)
                c = (char)tolower((unsigned char)c);

            // Prusa SLA (.sl1, .sl1s): thumbnail/thumbnail400x300.png, thumbnail/*.png
            // MakerBot (.makerbot): thumbnail_*.png
            if ((lower.find("thumbnail") != std::string::npos || lower.find("preview") != std::string::npos) &&
                (lower.ends_with(".png") || lower.ends_with(".jpg") || lower.ends_with(".jpeg") ||
                 lower.ends_with(".emf"))) {
                matchedEntry = &entry;
                break;
            }
        }
    }

    // 3. Fallback: Any first PNG or JPG inside the package
    if (!matchedEntry) {
        for (const auto& entry : entries) {
            std::string lower = entry.name;
            for (char& c : lower)
                c = (char)tolower((unsigned char)c);
            if (lower.ends_with(".png") || lower.ends_with(".jpg") || lower.ends_with(".jpeg")) {
                matchedEntry = &entry;
                break;
            }
        }
    }

    if (!matchedEntry) return false;

    std::string matchedLower = matchedEntry->name;
    for (char& c : matchedLower)
        c = (char)tolower((unsigned char)c);
    if (matchedLower.ends_with(".emf")) {
        isEmf = true;
    }

    return ExtractZipFileData(zipData, zipSize, *matchedEntry, outImage);
}

// ---------------------------------------------------------------------------
// Legacy OLE/CFB Compound Document Extractor (.ppt, .doc, .xls)
// ---------------------------------------------------------------------------
bool ExtractOLEDocThumbnail(const uint8_t* p, size_t size, std::vector<uint8_t>& outImage, bool& outIsEmf) {
    outIsEmf = false;
    if (!p || size < 512) return false;
    static const uint8_t kCfbSig[8] = {0xd0, 0xcf, 0x11, 0xe0, 0xa1, 0xb1, 0x1a, 0xe1};
    if (memcmp(p, kCfbSig, 8) != 0) return false;

    // 1. First priority: Check for embedded high-res PNG / JPEG in the compound streams (e.g. Pictures stream)
    static const uint8_t kPngMagic[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
    size_t scanLimit = (std::min)(size, (size_t)16 * 1024 * 1024);
    for (size_t i = 0; i + 8 <= scanLimit; ++i) {
        if (memcmp(p + i, kPngMagic, 8) == 0) {
            for (size_t j = i + 8; j + 8 <= size && j - i < 12 * 1024 * 1024; ++j) {
                if (p[j] == 'I' && p[j + 1] == 'E' && p[j + 2] == 'N' && p[j + 3] == 'D') {
                    size_t pngEnd = j + 8;
                    outImage.assign(p + i, p + pngEnd);
                    return true;
                }
            }
        }
    }

    // 2. Second priority: Parse SummaryInformation stream for PIDSI_THUMBNAIL (Property ID 17) DIB
    uint16_t secShift = *(const uint16_t*)(p + 30);
    if (secShift < 7 || secShift > 16) return false;
    size_t sectorSize = (size_t)1 << secShift;
    uint32_t dirStartSec = *(const uint32_t*)(p + 48);
    uint32_t miniCutoff = *(const uint32_t*)(p + 56);
    if (miniCutoff == 0) miniCutoff = 4096;

    std::vector<uint32_t> fat;
    for (size_t i = 0; i < 109 && (76 + (i + 1) * 4) <= size; ++i) {
        uint32_t sec = *(const uint32_t*)(p + 76 + i * 4);
        if (sec >= 0xFFFFFFFE) break;
        size_t secOffset = (size_t)(sec + 1) * sectorSize;
        if (secOffset + sectorSize > size) break;
        size_t count = sectorSize / 4;
        const uint32_t* pFat = (const uint32_t*)(p + secOffset);
        fat.insert(fat.end(), pFat, pFat + count);
    }

    std::vector<uint8_t> dirData;
    uint32_t curSec = dirStartSec;
    while (curSec < 0xFFFFFFFE && curSec < fat.size() && dirData.size() < 4 * 1024 * 1024) {
        size_t secOffset = (size_t)(curSec + 1) * sectorSize;
        if (secOffset + sectorSize > size) break;
        dirData.insert(dirData.end(), p + secOffset, p + secOffset + sectorSize);
        curSec = fat[curSec];
    }

    for (size_t pos = 0; pos + 128 <= dirData.size(); pos += 128) {
        const uint8_t* entry = dirData.data() + pos;
        uint16_t nameLen = *(const uint16_t*)(entry + 64);
        uint8_t entryType = entry[66];
        uint32_t startSec = *(const uint32_t*)(entry + 116);
        uint64_t streamSize = *(const uint64_t*)(entry + 120);

        if (nameLen > 2 && nameLen <= 64 && entryType == 2 && streamSize >= miniCutoff && streamSize < 50 * 1024 * 1024) {
            std::wstring name((const wchar_t*)entry, nameLen / 2);
            if (name.find(L"SummaryInformation") != std::wstring::npos ||
                name.find(L"C3teagxw") != std::wstring::npos) {
                std::vector<uint8_t> summaryData;
                uint32_t sSec = startSec;
                while (sSec < 0xFFFFFFFE && sSec < fat.size() && summaryData.size() < streamSize) {
                    size_t secOffset = (size_t)(sSec + 1) * sectorSize;
                    if (secOffset + sectorSize > size) break;
                    summaryData.insert(summaryData.end(), p + secOffset, p + secOffset + sectorSize);
                    sSec = fat[sSec];
                }
                if (summaryData.size() > streamSize) summaryData.resize((size_t)streamSize);

                if (summaryData.size() >= 48) {
                    size_t secOffset = *(const uint32_t*)(summaryData.data() + 44);
                    if (secOffset + 8 <= summaryData.size()) {
                        uint32_t numProps = *(const uint32_t*)(summaryData.data() + secOffset + 4);
                        for (uint32_t pi = 0; pi < numProps && secOffset + 8 + ((size_t)pi + 1) * 8 <= summaryData.size();
                             ++pi) {
                            uint32_t propId = *(const uint32_t*)(summaryData.data() + secOffset + 8 + pi * 8);
                            uint32_t propOffset = *(const uint32_t*)(summaryData.data() + secOffset + 12 + pi * 8);

                            if (propId == 17 || propId == 10) { // PIDSI_THUMBNAIL or Solid Edge preview VT_CF
                                size_t pStart = secOffset + propOffset;
                                if (pStart + 16 <= summaryData.size()) {
                                    const uint8_t* propBytes = summaryData.data() + pStart;
                                    uint32_t propType = *(const uint32_t*)propBytes;
                                    if (propType == 71) { // VT_CF
                                        size_t rem = summaryData.size() - pStart;
                                        for (size_t off = 12; off + sizeof(BITMAPINFOHEADER) <= rem && off < 256;
                                             ++off) {
                                            const BITMAPINFOHEADER* bmi = (const BITMAPINFOHEADER*)(propBytes + off);
                                            if (bmi->biSize == 40 && bmi->biWidth > 0 && bmi->biHeight != 0 &&
                                                bmi->biPlanes == 1 &&
                                                (bmi->biBitCount == 1 || bmi->biBitCount == 4 || bmi->biBitCount == 8 ||
                                                 bmi->biBitCount == 16 || bmi->biBitCount == 24 ||
                                                 bmi->biBitCount == 32)) {
                                                // Construct standard BMP header + DIB (including palette for <= 8-bpp)
                                                uint32_t numColors =
                                                    (bmi->biBitCount <= 8)
                                                        ? (bmi->biClrUsed ? bmi->biClrUsed : (1u << bmi->biBitCount))
                                                        : 0u;
                                                size_t dibSize = rem - off;
                                                size_t minDibSize = 40 + (size_t)numColors * 4 + 16;
                                                if (dibSize < minDibSize) continue;
                                                outImage.resize(14 + dibSize);
                                                outImage[0] = 'B';
                                                outImage[1] = 'M';
                                                *(uint32_t*)&outImage[2] = (uint32_t)(14 + dibSize);
                                                *(uint32_t*)&outImage[6] = 0;
                                                *(uint32_t*)&outImage[10] = 14 + 40 + numColors * 4;
                                                memcpy(&outImage[14], propBytes + off, dibSize);
                                                return true;
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    return false;
}

} // namespace

HRESULT RenderZipDocStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!stream || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;
    std::vector<uint8_t> buf;
    if (!ReadSourceBytes(nullptr, stream, buf)) return E_FAIL;
    std::vector<uint8_t> imgBytes;
    bool isEmf = false;
    if (!ExtractZipDocImage(buf.data(), buf.size(), imgBytes, isEmf)) {
        if (!ExtractOLEDocThumbnail(buf.data(), buf.size(), imgBytes, isEmf)) {
            // Synthesis fallback for empty templates / documents (.dotx, .xltx, .potx, .sbsar, etc.)
            // Detect file type by contents
            std::string sampleStr((const char*)buf.data(), (std::min)(buf.size(), (size_t)4096));
            COLORREF barColor = RGB(0x2B, 0x57, 0x9A); // Word blue (.dotx)
            const wchar_t* badge = L"DOC";
            if (sampleStr.find("xl/") != std::string::npos || sampleStr.find("workbook") != std::string::npos) {
                barColor = RGB(0x21, 0x73, 0x46); // Excel green (.xltx)
                badge = L"XLS";
            } else if (sampleStr.find("ppt/") != std::string::npos ||
                       sampleStr.find("presentation") != std::string::npos) {
                barColor = RGB(0xD2, 0x47, 0x26); // PowerPoint orange (.potx)
                badge = L"PPT";
            } else if (buf.size() >= 4 && memcmp(buf.data(), "7z\xBC\xAF", 4) == 0) {
                barColor = RGB(0x9E, 0x2A, 0x2B); // Substance reddish-brown (.sbsar)
                badge = L"SBSAR";
            }

            UINT w = width > 0 ? width : 256;
            UINT h = height > 0 ? height : 256;
            BITMAPINFO bi{};
            bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bi.bmiHeader.biWidth = (LONG)w;
            bi.bmiHeader.biHeight = -(LONG)h;
            bi.bmiHeader.biPlanes = 1;
            bi.bmiHeader.biBitCount = 32;
            bi.bmiHeader.biCompression = BI_RGB;
            void* pBits = nullptr;
            HDC hdcScreen = GetDC(nullptr);
            HBITMAP hBmp = CreateDIBSection(hdcScreen, &bi, DIB_RGB_COLORS, &pBits, nullptr, 0);
            HDC memDC = CreateCompatibleDC(hdcScreen);
            ReleaseDC(nullptr, hdcScreen);
            if (hBmp && memDC) {
                HGDIOBJ oldBmp = SelectObject(memDC, hBmp);
                RECT rc{0, 0, (LONG)w, (LONG)h};
                HBRUSH bgBrush = CreateSolidBrush(RGB(248, 249, 250));
                FillRect(memDC, &rc, bgBrush);
                DeleteObject(bgBrush);

                // Draw document page outline
                RECT docRc{(LONG)(w * 0.12f), (LONG)(h * 0.08f), (LONG)(w * 0.88f), (LONG)(h * 0.92f)};
                HBRUSH pageBrush = CreateSolidBrush(RGB(255, 255, 255));
                FillRect(memDC, &docRc, pageBrush);
                DeleteObject(pageBrush);

                HPEN borderPen = CreatePen(PS_SOLID, 1, RGB(218, 224, 233));
                HGDIOBJ oldPen = SelectObject(memDC, borderPen);
                HGDIOBJ oldNullBrush = SelectObject(memDC, GetStockObject(NULL_BRUSH));
                Rectangle(memDC, docRc.left, docRc.top, docRc.right, docRc.bottom);
                SelectObject(memDC, oldNullBrush);
                SelectObject(memDC, oldPen);
                DeleteObject(borderPen);

                // Draw header colored accent bar
                RECT barRc{docRc.left, docRc.top, docRc.right, (LONG)(docRc.top + (docRc.bottom - docRc.top) * 0.28f)};
                HBRUSH barBrush = CreateSolidBrush(barColor);
                FillRect(memDC, &barRc, barBrush);
                DeleteObject(barBrush);

                // Draw badge text
                HFONT hFont = CreateFontW((int)((barRc.bottom - barRc.top) * 0.55f), 0, 0, 0, FW_BOLD, FALSE, FALSE,
                                          FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                          CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
                HGDIOBJ oldFont = SelectObject(memDC, hFont);
                SetBkMode(memDC, TRANSPARENT);
                SetTextColor(memDC, RGB(255, 255, 255));
                DrawTextW(memDC, badge, -1, &barRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                SelectObject(memDC, oldFont);
                DeleteObject(hFont);

                // Draw preview simulated document lines
                HPEN linePen = CreatePen(PS_SOLID, 2, RGB(225, 230, 238));
                oldPen = SelectObject(memDC, linePen);
                int lineYStart = (int)(barRc.bottom + (docRc.bottom - barRc.bottom) * 0.2f);
                int lineSpacing = (int)((docRc.bottom - barRc.bottom) * 0.15f);
                for (int l = 0; l < 4; ++l) {
                    int ly = lineYStart + l * lineSpacing;
                    if (ly < docRc.bottom - 10) {
                        MoveToEx(memDC, docRc.left + 16, ly, nullptr);
                        LineTo(memDC, (l == 3) ? (docRc.left + (docRc.right - docRc.left) / 2) : (docRc.right - 16),
                               ly);
                    }
                }
                SelectObject(memDC, oldPen);
                DeleteObject(linePen);

                SelectObject(memDC, oldBmp);
                DeleteDC(memDC);
                *outBitmap = hBmp;
                return S_OK;
            }
            if (memDC) DeleteDC(memDC);
            if (hBmp) DeleteObject(hBmp);
            return E_FAIL;
        }
    }

    if (isEmf) {
        return RenderEmfToBitmap(imgBytes.data(), imgBytes.size(), width, height, outBitmap);
    }
    return DecodeWicImage(imgBytes.data(), imgBytes.size(), width, height, outBitmap);
}

HRESULT RenderZipDocToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!filePath || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;
    std::vector<uint8_t> buf;
    if (!ReadSourceBytes(filePath, nullptr, buf)) return E_FAIL;
    std::vector<uint8_t> imgBytes;
    bool isEmf = false;
    if (!ExtractZipDocImage(buf.data(), buf.size(), imgBytes, isEmf)) {
        if (!ExtractOLEDocThumbnail(buf.data(), buf.size(), imgBytes, isEmf)) {
            // Synthesis fallback for empty templates / documents (.dotx, .xltx, .potx, .sbsar, etc.)
            // Detect file type by contents
            std::string sampleStr((const char*)buf.data(), (std::min)(buf.size(), (size_t)4096));
            COLORREF barColor = RGB(0x2B, 0x57, 0x9A); // Word blue (.dotx)
            const wchar_t* badge = L"DOC";
            if (sampleStr.find("xl/") != std::string::npos || sampleStr.find("workbook") != std::string::npos) {
                barColor = RGB(0x21, 0x73, 0x46); // Excel green (.xltx)
                badge = L"XLS";
            } else if (sampleStr.find("ppt/") != std::string::npos ||
                       sampleStr.find("presentation") != std::string::npos) {
                barColor = RGB(0xD2, 0x47, 0x26); // PowerPoint orange (.potx)
                badge = L"PPT";
            } else if (buf.size() >= 4 && memcmp(buf.data(), "7z\xBC\xAF", 4) == 0) {
                barColor = RGB(0x9E, 0x2A, 0x2B); // Substance reddish-brown (.sbsar)
                badge = L"SBSAR";
            }

            UINT w = width > 0 ? width : 256;
            UINT h = height > 0 ? height : 256;
            BITMAPINFO bi{};
            bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bi.bmiHeader.biWidth = (LONG)w;
            bi.bmiHeader.biHeight = -(LONG)h;
            bi.bmiHeader.biPlanes = 1;
            bi.bmiHeader.biBitCount = 32;
            bi.bmiHeader.biCompression = BI_RGB;
            void* pBits = nullptr;
            HDC hdcScreen = GetDC(nullptr);
            HBITMAP hBmp = CreateDIBSection(hdcScreen, &bi, DIB_RGB_COLORS, &pBits, nullptr, 0);
            HDC memDC = CreateCompatibleDC(hdcScreen);
            ReleaseDC(nullptr, hdcScreen);
            if (hBmp && memDC) {
                HGDIOBJ oldBmp = SelectObject(memDC, hBmp);
                RECT rc{0, 0, (LONG)w, (LONG)h};
                HBRUSH bgBrush = CreateSolidBrush(RGB(248, 249, 250));
                FillRect(memDC, &rc, bgBrush);
                DeleteObject(bgBrush);

                // Draw document page outline
                RECT docRc{(LONG)(w * 0.12f), (LONG)(h * 0.08f), (LONG)(w * 0.88f), (LONG)(h * 0.92f)};
                HBRUSH pageBrush = CreateSolidBrush(RGB(255, 255, 255));
                FillRect(memDC, &docRc, pageBrush);
                DeleteObject(pageBrush);

                HPEN borderPen = CreatePen(PS_SOLID, 1, RGB(218, 224, 233));
                HGDIOBJ oldPen = SelectObject(memDC, borderPen);
                HGDIOBJ oldNullBrush = SelectObject(memDC, GetStockObject(NULL_BRUSH));
                Rectangle(memDC, docRc.left, docRc.top, docRc.right, docRc.bottom);
                SelectObject(memDC, oldNullBrush);
                SelectObject(memDC, oldPen);
                DeleteObject(borderPen);

                // Draw header colored accent bar
                RECT barRc{docRc.left, docRc.top, docRc.right, (LONG)(docRc.top + (docRc.bottom - docRc.top) * 0.28f)};
                HBRUSH barBrush = CreateSolidBrush(barColor);
                FillRect(memDC, &barRc, barBrush);
                DeleteObject(barBrush);

                // Draw badge text
                HFONT hFont = CreateFontW((int)((barRc.bottom - barRc.top) * 0.55f), 0, 0, 0, FW_BOLD, FALSE, FALSE,
                                          FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                          CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
                HGDIOBJ oldFont = SelectObject(memDC, hFont);
                SetBkMode(memDC, TRANSPARENT);
                SetTextColor(memDC, RGB(255, 255, 255));
                DrawTextW(memDC, badge, -1, &barRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                SelectObject(memDC, oldFont);
                DeleteObject(hFont);

                // Draw preview simulated document lines
                HPEN linePen = CreatePen(PS_SOLID, 2, RGB(225, 230, 238));
                oldPen = SelectObject(memDC, linePen);
                int lineYStart = (int)(barRc.bottom + (docRc.bottom - barRc.bottom) * 0.2f);
                int lineSpacing = (int)((docRc.bottom - barRc.bottom) * 0.15f);
                for (int l = 0; l < 4; ++l) {
                    int ly = lineYStart + l * lineSpacing;
                    if (ly < docRc.bottom - 10) {
                        MoveToEx(memDC, docRc.left + 16, ly, nullptr);
                        LineTo(memDC, (l == 3) ? (docRc.left + (docRc.right - docRc.left) / 2) : (docRc.right - 16),
                               ly);
                    }
                }
                SelectObject(memDC, oldPen);
                DeleteObject(linePen);

                SelectObject(memDC, oldBmp);
                DeleteDC(memDC);
                *outBitmap = hBmp;
                return S_OK;
            }
            if (memDC) DeleteDC(memDC);
            if (hBmp) DeleteObject(hBmp);
            return E_FAIL;
        }
    }

    if (isEmf) {
        return RenderEmfToBitmap(imgBytes.data(), imgBytes.size(), width, height, outBitmap);
    }
    return DecodeWicImage(imgBytes.data(), imgBytes.size(), width, height, outBitmap);
}

HRESULT RenderZipDocStreamToWindow(IStream* stream, HWND hwnd) {
    if (!stream || !IsWindow(hwnd)) return E_INVALIDARG;
    RECT rc{};
    GetClientRect(hwnd, &rc);
    int width = rc.right - rc.left;
    int height = rc.bottom - rc.top;
    if (width <= 0 || height <= 0) return S_OK;

    HBITMAP bitmap = nullptr;
    HRESULT hr = RenderZipDocStreamToBitmap(stream, (UINT)width, (UINT)height, &bitmap);
    if (FAILED(hr) || !bitmap) return hr;

    hr = RenderBitmapToWindow(bitmap, hwnd);
    DeleteObject(bitmap);
    return hr;
}

HRESULT RenderZipDocToWindow(const wchar_t* filePath, HWND hwnd) {
    if (!filePath || !IsWindow(hwnd)) return E_INVALIDARG;
    Microsoft::WRL::ComPtr<IStream> stream;
    HRESULT hr = SHCreateStreamOnFileEx(filePath, STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL, FALSE,
                                        nullptr, &stream);
    if (FAILED(hr)) return hr;
    return RenderZipDocStreamToWindow(stream.Get(), hwnd);
}

} // namespace ShellThumbs
