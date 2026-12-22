// SPDX-License-Identifier: MIT
// ZipExtractor.h: Lightweight in-memory ZIP/OPC reader, DEFLATE (puff) / Zstd decompressor,
// and WIC image-to-HBITMAP helper used by container-based formats (.3mf, .docx, .epub, etc.).
#pragma once
#include <windows.h>
#include <wincodec.h>
#include <shlwapi.h>
#include <wrl/client.h>
#include <vector>
#include <string>
#include <algorithm>
#include <cstdint>
#include <cstring>

extern "C" {
#include "../formats/model3d/puff.h"
}
#include "../../third_party/zstd/zstd.h"

#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")

namespace ShellThumbs {

/// Returns true if Windows is configured to use dark mode for applications.
inline bool IsHostDarkMode() {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", 0,
                      KEY_READ, &hKey) == ERROR_SUCCESS) {
        DWORD val = 1;
        DWORD cb = sizeof(val);
        LSTATUS st =
            RegQueryValueExW(hKey, L"AppsUseLightTheme", nullptr, nullptr, reinterpret_cast<LPBYTE>(&val), &cb);
        RegCloseKey(hKey);
        if (st == ERROR_SUCCESS) {
            return val == 0;
        }
    }
    return false;
}

template <typename T> inline T ReadUnalignedLE(const uint8_t* ptr) {
    T val{};
    std::memcpy(&val, ptr, sizeof(T));
    return val;
}

struct ZipEntry {
    std::string name;
    uint16_t method{0};
    uint64_t compSize{0};
    uint64_t uncompSize{0};
    uint64_t localOffset{0};
};

/// Reads up to `maxBytes` from `stream` (preferred) or `filePath` into `outBuf`.
/// Returns false if both sources are null/unreadable or empty.
inline bool ReadSourceBytes(const wchar_t* filePath, IStream* stream, std::vector<uint8_t>& outBuf,
                            size_t maxBytes = 64 * 1024 * 1024) {
    outBuf.clear();
    if (stream) {
        STATSTG stat{};
        if (SUCCEEDED(stream->Stat(&stat, STATFLAG_DEFAULT)) && stat.cbSize.QuadPart > 0) {
            size_t total = (size_t)stat.cbSize.QuadPart;
            size_t readLen = (std::min)(total, maxBytes);
            outBuf.resize(readLen);
            LARGE_INTEGER zero{};
            stream->Seek(zero, STREAM_SEEK_SET, nullptr);
            ULONG read = 0;
            HRESULT hr = stream->Read(outBuf.data(), (ULONG)readLen, &read);
            if (SUCCEEDED(hr) && read > 0) {
                outBuf.resize(read);
                return true;
            }
        }
    }

    if (filePath && *filePath) {
        HANDLE hFile = CreateFileW(filePath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                                   FILE_ATTRIBUTE_NORMAL, nullptr);
        if (hFile != INVALID_HANDLE_VALUE) {
            LARGE_INTEGER li;
            if (GetFileSizeEx(hFile, &li) && li.QuadPart > 0) {
                size_t total = (size_t)li.QuadPart;
                size_t readLen = (std::min)(total, maxBytes);
                outBuf.resize(readLen);
                DWORD read = 0;
                BOOL ok = ReadFile(hFile, outBuf.data(), (DWORD)readLen, &read, nullptr);
                CloseHandle(hFile);
                if (ok && read > 0) {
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

/// Parses the ZIP End-of-Central-Directory (EOCD) and Central Directory (including ZIP64)
/// from an in-memory buffer `p` of length `size`, populating `entries`.
inline bool ReadZipCentralDirectory(const uint8_t* p, size_t size, std::vector<ZipEntry>& entries) {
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

    uint64_t cdOffset = ReadUnalignedLE<uint32_t>(&p[eocdPos + 16]);
    uint64_t totalEntries = ReadUnalignedLE<uint16_t>(&p[eocdPos + 10]);

    // Check for Zip64 end of central directory locator (PK\x06\x07)
    if (eocdPos >= 20) {
        size_t locSearchStart = eocdPos > 64 ? eocdPos - 64 : 0;
        for (size_t i = eocdPos - 20; i >= locSearchStart; --i) {
            if (p[i] == 'P' && p[i + 1] == 'K' && p[i + 2] == 0x06 && p[i + 3] == 0x07) {
                uint64_t offset64 = ReadUnalignedLE<uint64_t>(&p[i + 8]);
                if (offset64 <= size && size - offset64 >= 56 && p[offset64] == 'P' && p[offset64 + 1] == 'K' &&
                    p[offset64 + 2] == 0x06 && p[offset64 + 3] == 0x06) {
                    totalEntries = ReadUnalignedLE<uint64_t>(&p[offset64 + 32]);
                    cdOffset = ReadUnalignedLE<uint64_t>(&p[offset64 + 48]);
                }
                break;
            }
            if (i == 0) break;
        }
    }

    if (cdOffset >= size) return false;

    size_t cur = (size_t)cdOffset;
    for (uint64_t i = 0; i < totalEntries && cur + 46 <= size; ++i) {
        if (p[cur] != 'P' || p[cur + 1] != 'K' || p[cur + 2] != 0x01 || p[cur + 3] != 0x02) break;
        uint16_t method = ReadUnalignedLE<uint16_t>(&p[cur + 10]);
        uint64_t compSize = ReadUnalignedLE<uint32_t>(&p[cur + 20]);
        uint64_t uncompSize = ReadUnalignedLE<uint32_t>(&p[cur + 24]);
        uint16_t nameLen = ReadUnalignedLE<uint16_t>(&p[cur + 28]);
        uint16_t extraLen = ReadUnalignedLE<uint16_t>(&p[cur + 30]);
        uint16_t commentLen = ReadUnalignedLE<uint16_t>(&p[cur + 32]);
        uint64_t localOffset = ReadUnalignedLE<uint32_t>(&p[cur + 42]);

        if (cur + 46 + nameLen > size) break;
        std::string name((const char*)&p[cur + 46], nameLen);

        // Check Zip64 extra field (tag 0x0001)
        if (extraLen >= 4 && cur + 46 + nameLen + extraLen <= size) {
            size_t exCur = cur + 46 + nameLen;
            size_t exEnd = exCur + extraLen;
            while (exCur + 4 <= exEnd) {
                uint16_t tag = ReadUnalignedLE<uint16_t>(&p[exCur]);
                uint16_t tagLen = ReadUnalignedLE<uint16_t>(&p[exCur + 2]);
                exCur += 4;
                if (exCur + tagLen > exEnd) break;
                if (tag == 0x0001) {
                    size_t fCur = exCur;
                    if (uncompSize == 0xFFFFFFFF && fCur + 8 <= exCur + tagLen) {
                        uncompSize = ReadUnalignedLE<uint64_t>(&p[fCur]);
                        fCur += 8;
                    }
                    if (compSize == 0xFFFFFFFF && fCur + 8 <= exCur + tagLen) {
                        compSize = ReadUnalignedLE<uint64_t>(&p[fCur]);
                        fCur += 8;
                    }
                    if (localOffset == 0xFFFFFFFF && fCur + 8 <= exCur + tagLen) {
                        localOffset = ReadUnalignedLE<uint64_t>(&p[fCur]);
                        fCur += 8;
                    }
                }
                exCur += tagLen;
            }
        }

        entries.push_back({name, method, compSize, uncompSize, localOffset});
        cur += 46 + nameLen + extraLen + commentLen;
    }
    return !entries.empty();
}

/// Decompresses a single `ZipEntry` (Stored=0, Deflate=8 via puff, Zstd=93) into `out`.
/// Returns false on bounds/header mismatch or decompression failure.
inline bool ExtractZipFileData(const uint8_t* p, size_t size, const ZipEntry& entry, std::vector<uint8_t>& out) {
    if (size < 30 || entry.localOffset > size - 30) return false;
    const uint8_t* loc = &p[entry.localOffset];
    if (loc[0] != 'P' || loc[1] != 'K' || loc[2] != 0x03 || loc[3] != 0x04) return false;

    uint16_t nameLen = ReadUnalignedLE<uint16_t>(&loc[26]);
    uint16_t extraLen = ReadUnalignedLE<uint16_t>(&loc[28]);
    size_t dataOffset = (size_t)entry.localOffset + 30 + nameLen + extraLen;
    if (entry.compSize > size || dataOffset > size - (size_t)entry.compSize) return false;

    const uint8_t* src = &p[dataOffset];
    if (entry.method == 0) { // Stored
        out.assign(src, src + entry.compSize);
        return true;
    } else if (entry.method == 8) { // Deflate
        if (entry.uncompSize > 128 * 1024 * 1024) return false;
        out.resize((size_t)entry.uncompSize);
        unsigned long destLen = (unsigned long)entry.uncompSize;
        unsigned long srcLen = (unsigned long)entry.compSize;
        int r = puff(out.data(), &destLen, src, &srcLen);
        return r == 0 && destLen == (unsigned long)entry.uncompSize;
    } else if (entry.method == 93) { // Zstandard (zstd)
        if (entry.uncompSize > 128 * 1024 * 1024) return false;
        out.resize((size_t)entry.uncompSize);
        size_t dSize = ZSTD_decompress(out.data(), out.size(), src, (size_t)entry.compSize);
        if (!ZSTD_isError(dSize)) {
            out.resize(dSize);
            return true;
        }
    }
    return false;
}

/// Decodes an in-memory image (PNG/JPEG/BMP/GIF/TIFF) via WIC, scales it to fit
/// `(reqWidth, reqHeight)` preserving aspect ratio, and outputs a 32-bpp premultiplied DIB.
inline HRESULT DecodeWicImage(const uint8_t* data, size_t size, UINT reqWidth, UINT reqHeight, HBITMAP* outBitmap) {
    if (!data || !size || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;

    Microsoft::WRL::ComPtr<IWICImagingFactory> factory;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
    if (FAILED(hr)) return hr;

    Microsoft::WRL::ComPtr<IWICStream> wicStream;
    hr = factory->CreateStream(&wicStream);
    if (FAILED(hr)) return hr;

    hr = wicStream->InitializeFromMemory((BYTE*)data, (DWORD)size);
    if (FAILED(hr)) return hr;

    Microsoft::WRL::ComPtr<IWICBitmapDecoder> decoder;
    hr = factory->CreateDecoderFromStream(wicStream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder);
    if (FAILED(hr)) return hr;

    Microsoft::WRL::ComPtr<IWICBitmapFrameDecode> frame;
    hr = decoder->GetFrame(0, &frame);
    if (FAILED(hr)) return hr;

    UINT origW = 0, origH = 0;
    if (FAILED(frame->GetSize(&origW, &origH)) || !origW || !origH) return E_FAIL;

    Microsoft::WRL::ComPtr<IWICBitmapSource> source = frame;

    if (reqWidth > 0 && reqHeight > 0 && (origW > reqWidth || origH > reqHeight)) {
        float scale = (std::min)((float)reqWidth / origW, (float)reqHeight / origH);
        UINT targetW = (std::max)(1U, (UINT)(origW * scale));
        UINT targetH = (std::max)(1U, (UINT)(origH * scale));

        Microsoft::WRL::ComPtr<IWICBitmapScaler> scaler;
        if (SUCCEEDED(factory->CreateBitmapScaler(&scaler))) {
            if (SUCCEEDED(scaler->Initialize(source.Get(), targetW, targetH, WICBitmapInterpolationModeFant))) {
                source = scaler;
            }
        }
    }

    Microsoft::WRL::ComPtr<IWICFormatConverter> converter;
    hr = factory->CreateFormatConverter(&converter);
    if (FAILED(hr)) return hr;

    hr = converter->Initialize(source.Get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0.0,
                               WICBitmapPaletteTypeCustom);
    if (FAILED(hr)) return hr;

    UINT finalW = 0, finalH = 0;
    if (FAILED(converter->GetSize(&finalW, &finalH)) || !finalW || !finalH) return E_FAIL;

    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = (LONG)finalW;
    bi.bmiHeader.biHeight = -(LONG)finalH;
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

/// Paints `bitmap` centered and aspect-fitted onto `hwnd` using GDI StretchBlt.
inline HRESULT RenderBitmapToWindow(HBITMAP bitmap, HWND hwnd) {
    if (!bitmap || !IsWindow(hwnd)) return E_INVALIDARG;

    RECT rc{};
    GetClientRect(hwnd, &rc);
    int width = rc.right - rc.left;
    int height = rc.bottom - rc.top;
    if (width <= 0 || height <= 0) return S_OK;

    HDC windowDc = GetDC(hwnd);
    if (!windowDc) return E_FAIL;
    HDC memoryDc = CreateCompatibleDC(windowDc);
    if (!memoryDc) {
        ReleaseDC(hwnd, windowDc);
        return E_OUTOFMEMORY;
    }
    HGDIOBJ old = SelectObject(memoryDc, bitmap);

    BITMAP bm{};
    GetObjectW(bitmap, sizeof(bm), &bm);

    HBRUSH bgBrush = CreateSolidBrush(IsHostDarkMode() ? RGB(25, 25, 25) : RGB(255, 255, 255));
    if (bgBrush) {
        FillRect(windowDc, &rc, bgBrush);
        DeleteObject(bgBrush);
    }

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

} // namespace ShellThumbs
