// SPDX-License-Identifier: MIT
// CdrRender.cpp: ShellThumbs thumbnail and preview renderer for cdr formats.
#include "CdrRender.h"
#include <wincodec.h>
#include <shlwapi.h>
#include <wrl/client.h>
#include <vector>
#include <string>
#include <algorithm>
#include <cstdint>

extern "C" {
#include "../model3d/puff.h"
}

#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")

using Microsoft::WRL::ComPtr;

namespace {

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

struct ZipEntry {
    std::string name;
    uint16_t method;
    uint32_t compSize;
    uint32_t uncompSize;
    uint32_t localOffset;
};

bool ReadZipCentralDirectory(const uint8_t* p, size_t size, std::vector<ZipEntry>& entries) {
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
    if (cdOffset >= size) return false;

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

bool ExtractZipFileData(const uint8_t* p, size_t size, const ZipEntry& entry, std::vector<uint8_t>& out) {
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
        if (entry.uncompSize == 0 || entry.uncompSize > 64 * 1024 * 1024) return false; // Sanity limit 64MB
        out.resize(entry.uncompSize);
        unsigned long destLen = entry.uncompSize;
        unsigned long srcLen = entry.compSize;
        int r = puff(out.data(), &destLen, src, &srcLen);
        return r == 0 && destLen == entry.uncompSize;
    }
    return false;
}

static bool str_ends_with_ci(const std::string& str, const std::string& suffix) {
    if (str.size() < suffix.size()) return false;
    size_t start = str.size() - suffix.size();
    for (size_t i = 0; i < suffix.size(); ++i) {
        if (tolower((unsigned char)str[start + i]) != tolower((unsigned char)suffix[i])) return false;
    }
    return true;
}

bool ValidateImageBytes(const uint8_t* data, size_t size) {
    if (!data || size < 14) return false;
    // BMP: "BM"
    if (data[0] == 0x42 && data[1] == 0x4D) {
        if (size < 54) return false;
        uint32_t dibHdrSize = *(const uint32_t*)&data[14];
        if (dibHdrSize < 12 || dibHdrSize > 124) return false;
        return true;
    }
    // PNG: \x89PNG
    if (size >= 8 && data[0] == 0x89 && data[1] == 'P' && data[2] == 'N' && data[3] == 'G') {
        return true;
    }
    // JPEG: \xFF\xD8
    if (size >= 3 && data[0] == 0xFF && data[1] == 0xD8) {
        return true;
    }
    return false;
}

bool ExtractCdrThumbnailZip(const uint8_t* p, size_t size, std::vector<uint8_t>& outImage) {
    std::vector<ZipEntry> entries;
    if (!ReadZipCentralDirectory(p, size, entries)) return false;

    // Categorize potential thumbnail entries
    const ZipEntry* pThumbBmp = nullptr;
    const ZipEntry* pPage1Bmp = nullptr;
    const ZipEntry* pOtherBmp = nullptr;
    const ZipEntry* pAnyImage = nullptr;

    for (const auto& e : entries) {
        std::string lower = e.name;
        for (char& c : lower)
            c = (char)tolower((unsigned char)c);

        if (lower == "metadata/thumbnails/thumbnail.bmp" || str_ends_with_ci(lower, "/thumbnail.bmp")) {
            pThumbBmp = &e;
        } else if (lower == "metadata/thumbnails/page1.bmp" || str_ends_with_ci(lower, "/page1.bmp")) {
            if (!pPage1Bmp) pPage1Bmp = &e;
        } else if (lower.find("thumbnails/") != std::string::npos && str_ends_with_ci(lower, ".bmp")) {
            if (!pOtherBmp) pOtherBmp = &e;
        } else if (str_ends_with_ci(lower, ".bmp") || str_ends_with_ci(lower, ".png") ||
                   str_ends_with_ci(lower, ".jpg")) {
            if (!pAnyImage) pAnyImage = &e;
        }
    }

    const ZipEntry* candidateOrder[] = {pThumbBmp, pPage1Bmp, pOtherBmp, pAnyImage};
    for (const ZipEntry* cand : candidateOrder) {
        if (!cand) continue;
        std::vector<uint8_t> temp;
        if (ExtractZipFileData(p, size, *cand, temp) && ValidateImageBytes(temp.data(), temp.size())) {
            outImage = std::move(temp);
            return true;
        }
    }

    return false;
}

// Fallback for legacy CorelDRAW (RIFF CDR)
bool ExtractCdrThumbnailRiff(const uint8_t* p, size_t size, std::vector<uint8_t>& outImage) {
    if (!p || size < 32) return false;
    if (p[0] != 'R' || p[1] != 'I' || p[2] != 'F' || p[3] != 'F') return false;
    if (p[8] != 'C' || p[9] != 'D' || p[10] != 'R' || p[11] != ' ') return false;

    // Scan chunks for 'DISP' or 'bmp '
    size_t cur = 12;
    while (cur + 8 <= size) {
        uint32_t chunkId = *(const uint32_t*)&p[cur];
        uint32_t chunkLen = *(const uint32_t*)&p[cur + 4];
        cur += 8;
        if (cur + chunkLen > size) break;

        // DISP chunk contains Windows clipboard DIB
        if (chunkId == 0x50534944) { // 'DISP'
            if (chunkLen >= 4 + sizeof(BITMAPINFOHEADER)) {
                uint32_t cfType = *(const uint32_t*)&p[cur];
                if (cfType == 8 /* CF_DIB */ || cfType == 2 /* CF_BITMAP */) {
                    const uint8_t* dibData = &p[cur + 4];
                    size_t dibLen = chunkLen - 4;
                    const BITMAPINFOHEADER* bih = (const BITMAPINFOHEADER*)dibData;
                    if (bih->biSize >= 40 && bih->biWidth > 0 && bih->biHeight != 0) {
                        uint32_t paletteSize = 0;
                        if (bih->biBitCount <= 8) {
                            uint32_t colors = bih->biClrUsed ? bih->biClrUsed : (1U << bih->biBitCount);
                            paletteSize = colors * 4;
                        } else if (bih->biCompression == BI_BITFIELDS) {
                            paletteSize = 12;
                        }

                        uint32_t offBits = 14 + bih->biSize + paletteSize;
                        uint32_t totalBmpSize = 14 + (uint32_t)dibLen;

                        outImage.resize(totalBmpSize);
                        uint8_t* dst = outImage.data();

                        // BITMAPFILEHEADER
                        dst[0] = 0x42;
                        dst[1] = 0x4D; // 'BM'
                        *(uint32_t*)&dst[2] = totalBmpSize;
                        *(uint16_t*)&dst[6] = 0;
                        *(uint16_t*)&dst[8] = 0;
                        *(uint32_t*)&dst[10] = offBits;

                        memcpy(&dst[14], dibData, dibLen);
                        return true;
                    }
                }
            }
        } else if (chunkId == 0x20706D62) { // 'bmp '
            if (chunkLen > 14 && p[cur] == 0x42 && p[cur + 1] == 0x4D) {
                outImage.assign(&p[cur], &p[cur + chunkLen]);
                return true;
            }
        }

        // Chunks are 2-byte aligned
        cur += (chunkLen + 1) & ~1ULL;
    }
    return false;
}

bool ExtractCdrThumbnail(const uint8_t* p, size_t size, std::vector<uint8_t>& outImage) {
    if (!p || size < 16) return false;
    // 1. Modern ZIP-based CorelDRAW
    if (ExtractCdrThumbnailZip(p, size, outImage)) return true;
    // 2. Legacy RIFF-based CorelDRAW
    if (ExtractCdrThumbnailRiff(p, size, outImage)) return true;
    return false;
}

bool ReadSourceBytes(const wchar_t* filePath, IStream* stream, std::vector<uint8_t>& outBuf) {
    if (stream) {
        STATSTG stat{};
        if (SUCCEEDED(stream->Stat(&stat, STATFLAG_NONAME)) && stat.cbSize.QuadPart > 0) {
            size_t total = (size_t)stat.cbSize.QuadPart;
            size_t readLen = (std::min)(total, (size_t)64 * 1024 * 1024);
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
            LARGE_INTEGER li;
            if (GetFileSizeEx(hFile, &li) && li.QuadPart > 0) {
                size_t total = (size_t)li.QuadPart;
                size_t readLen = (std::min)(total, (size_t)64 * 1024 * 1024);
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

} // namespace

HRESULT RenderCdrStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!stream || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;
    std::vector<uint8_t> buf;
    if (!ReadSourceBytes(nullptr, stream, buf)) return E_FAIL;
    std::vector<uint8_t> imgBytes;
    if (!ExtractCdrThumbnail(buf.data(), buf.size(), imgBytes)) return E_FAIL;
    return DecodeWicImage(imgBytes.data(), imgBytes.size(), width, height, outBitmap);
}

HRESULT RenderCdrToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!filePath || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;
    std::vector<uint8_t> buf;
    if (!ReadSourceBytes(filePath, nullptr, buf)) return E_FAIL;
    std::vector<uint8_t> imgBytes;
    if (!ExtractCdrThumbnail(buf.data(), buf.size(), imgBytes)) return E_FAIL;
    return DecodeWicImage(imgBytes.data(), imgBytes.size(), width, height, outBitmap);
}

HRESULT RenderCdrStreamToWindow(IStream* stream, HWND hwnd) {
    if (!stream || !IsWindow(hwnd)) return E_INVALIDARG;

    RECT rc{};
    GetClientRect(hwnd, &rc);
    int width = rc.right - rc.left;
    int height = rc.bottom - rc.top;
    if (width <= 0 || height <= 0) return S_OK;

    HBITMAP bitmap = nullptr;
    HRESULT hr = RenderCdrStreamToBitmap(stream, (UINT)width, (UINT)height, &bitmap);
    if (FAILED(hr) || !bitmap) return hr;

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

HRESULT RenderCdrToWindow(const wchar_t* filePath, HWND hwnd) {
    if (!filePath || !IsWindow(hwnd)) return E_INVALIDARG;
    ComPtr<IStream> stream;
    HRESULT hr = SHCreateStreamOnFileEx(filePath, STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL, FALSE,
                                        nullptr, &stream);
    if (FAILED(hr)) return hr;
    return RenderCdrStreamToWindow(stream.Get(), hwnd);
}
