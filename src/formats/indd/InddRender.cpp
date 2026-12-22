// SPDX-License-Identifier: MIT
// InddRender.cpp: ShellThumbs thumbnail and preview renderer for indd formats.
// InddRender.cpp - Adobe InDesign (.indd) and InDesign Markup Language (.idml)
// thumbnail and preview handler.
//
// Strategy:
//   IDML: Standard ZIP archive containing META-INF/metadata.xml with an
//         XMP packet that holds a base64-encoded JPEG thumbnail in xmpGImg:image.
//
//   INDD: Binary InDesign document. Contains one or more embedded XMP packets
//         (<?xpacket begin ... ?>  ...  <?xpacket end?>). The primary XMP packet
//         carries the same xmpGImg:image base64-encoded JPEG preview.
//
// Both formats embed a JPEG stored as a base64 string with XML entity &amp;#xA;
// acting as line-break separators. We strip those and raw-base64-decode to JPEG,
// then hand the JPEG bytes to WIC for scaling and HBITMAP production.

#include "InddRender.h"
#include <wincodec.h>
#include <shlwapi.h>
#include <wrl/client.h>
#include <vector>
#include <string>
#include <algorithm>
#include <cstdint>
#include <cstring>

extern "C" {
#include "../model3d/puff.h"
}

#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")

using Microsoft::WRL::ComPtr;

// ---------------------------------------------------------------------------
// Base64 decoder (no external dependencies)
// ---------------------------------------------------------------------------
namespace {

static const uint8_t kB64Table[256] = {
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 62,
    255, 255, 255, 63,  52,  53,  54,  55,  56,  57,  58,  59,  60,  61,  255, 255, 255, 0,   255, 255, 255, 0,
    1,   2,   3,   4,   5,   6,   7,   8,   9,   10,  11,  12,  13,  14,  15,  16,  17,  18,  19,  20,  21,  22,
    23,  24,  25,  255, 255, 255, 255, 255, 255, 26,  27,  28,  29,  30,  31,  32,  33,  34,  35,  36,  37,  38,
    39,  40,  41,  42,  43,  44,  45,  46,  47,  48,  49,  50,  51,  255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255};

// Decode base64 string view into output buffer.
// Accepts both raw base64 and strings containing whitespace / &#xA; entities.
bool Base64Decode(const char* src, size_t srcLen, std::vector<uint8_t>& out) {
    out.clear();
    out.reserve(srcLen * 3 / 4 + 4);

    uint32_t acc = 0;
    int bits = 0;
    size_t i = 0;
    while (i < srcLen) {
        // Skip whitespace
        if ((unsigned char)src[i] <= 0x20) {
            ++i;
            continue;
        }
        // Skip XML entity (e.g. &#xA;, &#xD;, etc.)
        if (src[i] == '&') {
            size_t j = i + 1;
            while (j < srcLen && src[j] != ';' && (unsigned char)src[j] > 0x20 && (j - i) < 10) {
                ++j;
            }
            if (j < srcLen && src[j] == ';') {
                i = j + 1;
                continue;
            }
        }
        uint8_t v = kB64Table[(unsigned char)src[i++]];
        if (v == 255) {
            if (src[i - 1] == '=') continue; // padding
            continue;                        // unknown char - skip
        }
        acc = (acc << 6) | v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back((uint8_t)(acc >> bits));
        }
    }
    return !out.empty();
}

// ---------------------------------------------------------------------------
// ZIP reader (same lightweight implementation as CDR/3MF/IDML readers)
// ---------------------------------------------------------------------------

struct ZipEntry {
    std::string name;
    uint16_t method;
    uint32_t compSize;
    uint32_t uncompSize;
    uint32_t localOffset;
};

static bool ReadZipCentralDirectory(const uint8_t* p, size_t size, std::vector<ZipEntry>& entries) {
    if (size < 22) return false;
    size_t searchStart = size > 65557 ? size - 65557 : 0;
    size_t eocdPos = 0;
    bool found = false;
    for (size_t i = size - 22; i >= searchStart; --i) {
        if (p[i] == 'P' && p[i + 1] == 'K' && p[i + 2] == 0x05 && p[i + 3] == 0x06) {
            eocdPos = i;
            found = true;
            break;
        }
        if (i == 0) break;
    }
    if (!found) return false;

    uint32_t cdOffset = *(const uint32_t*)&p[eocdPos + 16];
    uint16_t totalEntries = *(const uint16_t*)&p[eocdPos + 10];
    if (cdOffset >= (uint32_t)size) return false;

    size_t cur = cdOffset;
    for (uint16_t i = 0; i < totalEntries && cur + 46 <= size; ++i) {
        if (p[cur] != 'P' || p[cur + 1] != 'K' || p[cur + 2] != 0x01 || p[cur + 3] != 0x02) break;
        uint16_t method = *(const uint16_t*)&p[cur + 10];
        uint32_t compSize = *(const uint32_t*)&p[cur + 20];
        uint32_t uncompSize = *(const uint32_t*)&p[cur + 24];
        uint16_t nameLen = *(const uint16_t*)&p[cur + 28];
        uint16_t extraLen = *(const uint16_t*)&p[cur + 30];
        uint16_t commentLen = *(const uint16_t*)&p[cur + 32];
        uint32_t localOffset = *(const uint32_t*)&p[cur + 42];

        if (cur + 46 + nameLen > size) break;
        std::string name((const char*)&p[cur + 46], nameLen);
        entries.push_back({name, method, compSize, uncompSize, localOffset});
        cur += 46 + nameLen + extraLen + commentLen;
    }
    return !entries.empty();
}

static bool ExtractZipFileData(const uint8_t* p, size_t size, const ZipEntry& entry, std::vector<uint8_t>& out) {
    if (size < 30 || entry.localOffset > size - 30) return false;
    const uint8_t* loc = &p[entry.localOffset];
    if (loc[0] != 'P' || loc[1] != 'K' || loc[2] != 0x03 || loc[3] != 0x04) return false;

    uint16_t nameLen = *(const uint16_t*)&loc[26];
    uint16_t extraLen = *(const uint16_t*)&loc[28];
    size_t dataOffset = (size_t)entry.localOffset + 30 + nameLen + extraLen;
    if (dataOffset + entry.compSize > size) return false;

    const uint8_t* src = &p[dataOffset];
    if (entry.method == 0) {
        out.assign(src, src + entry.compSize);
        return true;
    } else if (entry.method == 8) {
        if (entry.uncompSize == 0 || entry.uncompSize > 64 * 1024 * 1024) return false;
        out.resize(entry.uncompSize);
        unsigned long destLen = entry.uncompSize;
        unsigned long srcLen = entry.compSize;
        int r = puff(out.data(), &destLen, src, &srcLen);
        return r == 0 && destLen == entry.uncompSize;
    }
    return false;
}

// ---------------------------------------------------------------------------
// Windows-compatible memmem replacement
// ---------------------------------------------------------------------------

static const void* MemSearch(const void* haystack, size_t haystackLen, const void* needle, size_t needleLen) {
    if (!needle || needleLen == 0) return haystack;
    if (needleLen > haystackLen) return nullptr;
    const char* h = (const char*)haystack;
    const char* n = (const char*)needle;
    size_t limit = haystackLen - needleLen;
    for (size_t i = 0; i <= limit; ++i) {
        if (h[i] == n[0] && memcmp(h + i, n, needleLen) == 0) return h + i;
    }
    return nullptr;
}

// ---------------------------------------------------------------------------
// XMP thumbnail extractor – shared by INDD and IDML
// ---------------------------------------------------------------------------

// Find and extract the base64 JPEG stored in xmpGImg:image inside an XMP block.
// xmp: pointer to the XMP text block, xmpLen: its byte length.
static bool ExtractXmpJpegThumbnail(const char* xmp, size_t xmpLen, std::vector<uint8_t>& outJpeg) {
    // Locate xmpGImg:image attribute: xmpGImg:image="..."
    static const char kAttr[] = "xmpGImg:image=\"";
    const char* pos = (const char*)MemSearch(xmp, xmpLen, kAttr, sizeof(kAttr) - 1);
    if (!pos) {
        // Try element form: <xmpGImg:image>...</xmpGImg:image>
        static const char kElemOpen[] = "<xmpGImg:image>";
        static const char kElemClose[] = "</xmpGImg:image>";
        const char* ePos = (const char*)MemSearch(xmp, xmpLen, kElemOpen, sizeof(kElemOpen) - 1);
        if (!ePos) return false;
        ePos += sizeof(kElemOpen) - 1;
        const char* eEnd =
            (const char*)MemSearch(ePos, xmpLen - (size_t)(ePos - xmp), kElemClose, sizeof(kElemClose) - 1);
        if (!eEnd) return false;
        return Base64Decode(ePos, (size_t)(eEnd - ePos), outJpeg);
    }
    pos += sizeof(kAttr) - 1;
    // Find closing "
    const char* end = (const char*)memchr(pos, '"', xmpLen - (size_t)(pos - xmp));
    if (!end) return false;
    return Base64Decode(pos, (size_t)(end - pos), outJpeg);
}

// ---------------------------------------------------------------------------
// WIC JPEG → HBITMAP
// ---------------------------------------------------------------------------

static HRESULT DecodeWicImage(const uint8_t* data, size_t size, UINT reqWidth, UINT reqHeight, HBITMAP* outBitmap) {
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
    bi.bmiHeader.biHeight = -(LONG)finalH; // top-down DIB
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
            *outBitmap = hBmp;
            return S_OK;
        }
        DeleteObject(hBmp);
    }
    return E_FAIL;
}

// ---------------------------------------------------------------------------
// File I/O helper
// ---------------------------------------------------------------------------

static bool ReadSourceBytes(const wchar_t* filePath, IStream* stream, std::vector<uint8_t>& outBuf) {
    if (stream) {
        STATSTG stat{};
        if (SUCCEEDED(stream->Stat(&stat, STATFLAG_NONAME)) && stat.cbSize.QuadPart > 0) {
            size_t total = (size_t)stat.cbSize.QuadPart;
            size_t readLen = (std::min)(total, (size_t)256 * 1024 * 1024);
            outBuf.resize(readLen);
            ULONG read = 0;
            LARGE_INTEGER zero{};
            stream->Seek(zero, STREAM_SEEK_SET, nullptr);
            HRESULT hr = stream->Read(outBuf.data(), (ULONG)readLen, &read);
            if (SUCCEEDED(hr) && read > 0) {
                outBuf.resize(read);
                return true;
            }
        }
    }

    if (filePath && *filePath) {
        HANDLE hFile = CreateFileW(filePath, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                   FILE_ATTRIBUTE_NORMAL, nullptr);
        if (hFile != INVALID_HANDLE_VALUE) {
            LARGE_INTEGER li{};
            if (GetFileSizeEx(hFile, &li) && li.QuadPart > 0) {
                size_t total = (size_t)li.QuadPart;
                size_t readLen = (std::min)(total, (size_t)256 * 1024 * 1024);
                outBuf.resize(readLen);
                DWORD read = 0;
                ReadFile(hFile, outBuf.data(), (DWORD)readLen, &read, nullptr);
                CloseHandle(hFile);
                if (read > 0) {
                    outBuf.resize(read);
                    return true;
                }
            } else {
                CloseHandle(hFile);
            }
        }
    }
    return false;
}

// ---------------------------------------------------------------------------
// IDML thumbnail extraction (ZIP → META-INF/metadata.xml → XMP)
// ---------------------------------------------------------------------------

static bool ExtractIdmlJpeg(const uint8_t* p, size_t size, std::vector<uint8_t>& outJpeg) {
    if (!p || size < 22) return false;

    // Verify ZIP signature
    if (p[0] != 'P' || p[1] != 'K' || p[2] != 0x03 || p[3] != 0x04) return false;

    std::vector<ZipEntry> entries;
    if (!ReadZipCentralDirectory(p, size, entries)) return false;

    // Find META-INF/metadata.xml (case-insensitive)
    for (const auto& e : entries) {
        std::string lower = e.name;
        for (char& c : lower)
            c = (char)tolower((unsigned char)c);
        if (lower == "meta-inf/metadata.xml") {
            std::vector<uint8_t> xml;
            if (!ExtractZipFileData(p, size, e, xml)) return false;
            return ExtractXmpJpegThumbnail((const char*)xml.data(), xml.size(), outJpeg);
        }
    }
    return false;
}

// ---------------------------------------------------------------------------
// INDD thumbnail extraction (scan binary for XMP packet, extract JPEG)
// ---------------------------------------------------------------------------

// INDD magic: 06 06 ED F5 D8 1D 46 E5 BD 31 EF E7 FE 74 B7 1D
static const uint8_t kInddMagic[] = {0x06, 0x06, 0xED, 0xF5, 0xD8, 0x1D, 0x46, 0xE5,
                                     0xBD, 0x31, 0xEF, 0xE7, 0xFE, 0x74, 0xB7, 0x1D};

static bool ExtractInddJpeg(const uint8_t* p, size_t size, std::vector<uint8_t>& outJpeg) {
    if (!p || size < 16) return false;

    // Verify INDD magic (first 16 bytes)
    if (memcmp(p, kInddMagic, 16) != 0) return false;

    static const char kXmpBegin[] = "<?xpacket begin=";
    static const size_t kPageSize = 4096;

    // The stream block payload size is declared at offset 24..26 in the master page header
    // (byte 24 = endianness: 1 = Little Endian, 2 = Big Endian; bytes 25..26 = payload size, standard 0x0F70 = 3952).
    size_t pagePayload = 3952;
    if (size >= 28) {
        uint8_t endian = p[24];
        if (endian == 1) {
            uint16_t val = (uint16_t)(p[25] | (p[26] << 8));
            if (val >= 512 && val <= 4080) pagePayload = val;
        } else if (endian == 2) {
            uint16_t val = (uint16_t)((p[25] << 8) | p[26]);
            if (val >= 512 && val <= 4080) pagePayload = val;
        }
    }

    // Scan for all XMP packets; take the one that has a thumbnail
    size_t scanPos = 0;
    while (scanPos + sizeof(kXmpBegin) <= size) {
        const uint8_t* found = (const uint8_t*)MemSearch(p + scanPos, size - scanPos, kXmpBegin, sizeof(kXmpBegin) - 1);
        if (!found) break;

        size_t pktStart = (size_t)(found - p);
        size_t startPage = (pktStart / kPageSize) * kPageSize;

        // Defragment INDD database pages starting from startPage
        std::vector<char> defrag;
        defrag.reserve(128 * 1024);
        for (size_t pageOffset = startPage; pageOffset + kPageSize <= size && defrag.size() < 2 * 1024 * 1024;
             pageOffset += kPageSize) {
            const char* pageData = (const char*)(p + pageOffset);
            size_t startInPage = (pageOffset == startPage) ? (pktStart - startPage) : 0;
            size_t maxInPage = (std::min)(kPageSize - 16, pagePayload);

            // Read actual text data up to null padding / trailer boundary
            size_t endInPage = startInPage;
            while (endInPage < maxInPage && pageData[endInPage] != '\0') {
                ++endInPage;
            }

            if (endInPage > startInPage) {
                defrag.insert(defrag.end(), pageData + startInPage, pageData + endInPage);
            }

            if (defrag.size() > 500) {
                size_t checkLen = (std::min)(defrag.size(), (size_t)4096);
                const char* checkPtr = defrag.data() + defrag.size() - checkLen;
                if (MemSearch(checkPtr, checkLen, "<?xpacket end=", 14) ||
                    MemSearch(checkPtr, checkLen, "</x:xmpmeta>", 12)) {
                    break;
                }
            }
        }

        if (!defrag.empty() && ExtractXmpJpegThumbnail(defrag.data(), defrag.size(), outJpeg)) return true;

        scanPos = pktStart + 1;
    }

    return false;
}

// ---------------------------------------------------------------------------
// Core render function (common to both formats)
// ---------------------------------------------------------------------------

enum class InddFormat { INDD, IDML };

static HRESULT RenderIndesignBuf(const uint8_t* buf, size_t bufSize, InddFormat fmt, UINT width, UINT height,
                                 HBITMAP* outBitmap) {
    if (!buf || !bufSize || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;

    std::vector<uint8_t> jpeg;
    bool ok = (fmt == InddFormat::IDML) ? ExtractIdmlJpeg(buf, bufSize, jpeg) : ExtractInddJpeg(buf, bufSize, jpeg);
    if (!ok || jpeg.empty()) return E_FAIL;

    // Validate JPEG magic
    if (jpeg.size() < 3 || jpeg[0] != 0xFF || jpeg[1] != 0xD8) return E_FAIL;

    return DecodeWicImage(jpeg.data(), jpeg.size(), width, height, outBitmap);
}

static HRESULT RenderToWindow(HBITMAP bitmap, HWND hwnd) {
    if (!bitmap || !IsWindow(hwnd)) return E_INVALIDARG;

    RECT rc{};
    GetClientRect(hwnd, &rc);
    int width = rc.right - rc.left;
    int height = rc.bottom - rc.top;
    if (width <= 0 || height <= 0) {
        DeleteObject(bitmap);
        return S_OK;
    }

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

} // anonymous namespace

// ===========================================================================
// Public API – INDD
// ===========================================================================

HRESULT RenderInddStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!stream || !outBitmap) return E_INVALIDARG;
    std::vector<uint8_t> buf;
    if (!ReadSourceBytes(nullptr, stream, buf)) return E_FAIL;
    return RenderIndesignBuf(buf.data(), buf.size(), InddFormat::INDD, width, height, outBitmap);
}

HRESULT RenderInddToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!filePath || !outBitmap) return E_INVALIDARG;
    std::vector<uint8_t> buf;
    if (!ReadSourceBytes(filePath, nullptr, buf)) return E_FAIL;
    return RenderIndesignBuf(buf.data(), buf.size(), InddFormat::INDD, width, height, outBitmap);
}

HRESULT RenderInddStreamToWindow(IStream* stream, HWND hwnd) {
    if (!stream || !IsWindow(hwnd)) return E_INVALIDARG;
    RECT rc{};
    GetClientRect(hwnd, &rc);
    UINT w = (UINT)(rc.right - rc.left);
    UINT h = (UINT)(rc.bottom - rc.top);
    HBITMAP bmp = nullptr;
    HRESULT hr = RenderInddStreamToBitmap(stream, w, h, &bmp);
    if (FAILED(hr) || !bmp) return hr;
    return RenderToWindow(bmp, hwnd);
}

HRESULT RenderInddToWindow(const wchar_t* filePath, HWND hwnd) {
    if (!filePath || !IsWindow(hwnd)) return E_INVALIDARG;
    ComPtr<IStream> stream;
    HRESULT hr = SHCreateStreamOnFileEx(filePath, STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL, FALSE,
                                        nullptr, &stream);
    if (FAILED(hr)) return hr;
    return RenderInddStreamToWindow(stream.Get(), hwnd);
}

// ===========================================================================
// Public API – IDML
// ===========================================================================

HRESULT RenderIdmlStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!stream || !outBitmap) return E_INVALIDARG;
    std::vector<uint8_t> buf;
    if (!ReadSourceBytes(nullptr, stream, buf)) return E_FAIL;
    return RenderIndesignBuf(buf.data(), buf.size(), InddFormat::IDML, width, height, outBitmap);
}

HRESULT RenderIdmlToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!filePath || !outBitmap) return E_INVALIDARG;
    std::vector<uint8_t> buf;
    if (!ReadSourceBytes(filePath, nullptr, buf)) return E_FAIL;
    return RenderIndesignBuf(buf.data(), buf.size(), InddFormat::IDML, width, height, outBitmap);
}

HRESULT RenderIdmlStreamToWindow(IStream* stream, HWND hwnd) {
    if (!stream || !IsWindow(hwnd)) return E_INVALIDARG;
    RECT rc{};
    GetClientRect(hwnd, &rc);
    UINT w = (UINT)(rc.right - rc.left);
    UINT h = (UINT)(rc.bottom - rc.top);
    HBITMAP bmp = nullptr;
    HRESULT hr = RenderIdmlStreamToBitmap(stream, w, h, &bmp);
    if (FAILED(hr) || !bmp) return hr;
    return RenderToWindow(bmp, hwnd);
}

HRESULT RenderIdmlToWindow(const wchar_t* filePath, HWND hwnd) {
    if (!filePath || !IsWindow(hwnd)) return E_INVALIDARG;
    ComPtr<IStream> stream;
    HRESULT hr = SHCreateStreamOnFileEx(filePath, STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL, FALSE,
                                        nullptr, &stream);
    if (FAILED(hr)) return hr;
    return RenderIdmlStreamToWindow(stream.Get(), hwnd);
}
