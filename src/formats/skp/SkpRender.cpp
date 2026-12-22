// SPDX-License-Identifier: MIT
// SkpRender.cpp: ShellThumbs thumbnail and preview renderer for skp formats.
#include "SkpRender.h"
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

static bool IsHostDarkMode() {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", 0,
                      KEY_READ, &hKey) == ERROR_SUCCESS) {
        DWORD val = 1;
        DWORD cb = sizeof(val);
        if (RegQueryValueExW(hKey, L"AppsUseLightTheme", nullptr, nullptr, reinterpret_cast<LPBYTE>(&val), &cb) ==
            ERROR_SUCCESS) {
            RegCloseKey(hKey);
            return val == 0;
        }
        RegCloseKey(hKey);
    }
    return false;
}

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

    uint16_t totalEntries = *(const uint16_t*)(p + eocdPos + 10);
    uint32_t cdOffset = *(const uint32_t*)(p + eocdPos + 16);
    if (cdOffset >= size) return false;

    size_t pos = cdOffset;
    for (uint16_t idx = 0; idx < totalEntries && pos + 46 <= eocdPos; ++idx) {
        if (p[pos] != 'P' || p[pos + 1] != 'K' || p[pos + 2] != 0x01 || p[pos + 3] != 0x02) break;

        uint16_t method = *(const uint16_t*)(p + pos + 10);
        uint32_t cSize = *(const uint32_t*)(p + pos + 20);
        uint32_t uSize = *(const uint32_t*)(p + pos + 24);
        uint16_t nameLen = *(const uint16_t*)(p + pos + 28);
        uint16_t extraLen = *(const uint16_t*)(p + pos + 30);
        uint16_t commentLen = *(const uint16_t*)(p + pos + 32);
        uint32_t lOffset = *(const uint32_t*)(p + pos + 42);

        if (pos + 46 + nameLen <= size) {
            std::string name((const char*)(p + pos + 46), nameLen);
            entries.push_back({name, method, cSize, uSize, lOffset});
        }
        pos += 46 + nameLen + extraLen + commentLen;
    }
    return !entries.empty();
}

bool ExtractZipEntry(const uint8_t* p, size_t size, const ZipEntry& entry, std::vector<uint8_t>& out) {
    if (size < 30 || entry.localOffset > size - 30) return false;
    const uint8_t* loc = p + entry.localOffset;
    if (loc[0] != 'P' || loc[1] != 'K' || loc[2] != 0x03 || loc[3] != 0x04) return false;

    uint16_t nLen = *(const uint16_t*)(loc + 26);
    uint16_t eLen = *(const uint16_t*)(loc + 28);
    size_t dataOffset = (size_t)entry.localOffset + 30 + nLen + eLen;
    if (dataOffset + entry.compSize > size) return false;

    const uint8_t* compData = p + dataOffset;

    if (entry.method == 0) { // Stored
        out.assign(compData, compData + entry.compSize);
        return true;
    } else if (entry.method == 8) { // Deflate
        if (entry.uncompSize > 128 * 1024 * 1024) return false;
        out.resize(entry.uncompSize);
        unsigned long destLen = entry.uncompSize;
        unsigned long srcLen = entry.compSize;
        int ret = puff(out.data(), &destLen, compData, &srcLen);
        return (ret == 0 && destLen == entry.uncompSize);
    }
    return false;
}

bool ReadSourceBytes(const wchar_t* filePath, IStream* stream, std::vector<uint8_t>& buf) {
    if (stream) {
        STATSTG stat{};
        if (FAILED(stream->Stat(&stat, STATFLAG_NONAME))) return false;
        size_t sz = (size_t)stat.cbSize.QuadPart;
        if (sz == 0 || sz > 150 * 1024 * 1024) return false;

        buf.resize(sz);
        LARGE_INTEGER zero{};
        stream->Seek(zero, STREAM_SEEK_SET, nullptr);
        ULONG totalRead = 0;
        while (totalRead < sz) {
            ULONG r = 0;
            if (FAILED(stream->Read(buf.data() + totalRead, (ULONG)(sz - totalRead), &r)) || r == 0) break;
            totalRead += r;
        }
        return totalRead > 0;
    }

    if (filePath && *filePath) {
        HANDLE hFile = CreateFileW(filePath, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                   FILE_ATTRIBUTE_NORMAL, nullptr);
        if (hFile == INVALID_HANDLE_VALUE) return false;
        LARGE_INTEGER sz{};
        if (!GetFileSizeEx(hFile, &sz) || sz.QuadPart == 0 || sz.QuadPart > 150 * 1024 * 1024) {
            CloseHandle(hFile);
            return false;
        }
        buf.resize((size_t)sz.QuadPart);
        DWORD read = 0;
        BOOL ok = ReadFile(hFile, buf.data(), (DWORD)buf.size(), &read, nullptr);
        CloseHandle(hFile);
        return (ok && read > 0);
    }
    return false;
}

bool ExtractSkpPreview(const uint8_t* p, size_t size, UINT reqW, UINT reqH, HBITMAP* outBitmap) {
    if (!p || size < 32 || !outBitmap) return false;
    *outBitmap = nullptr;

    // 1. Check if newer ZIP-based SketchUp file (starts with PK\x03\x04)
    if (p[0] == 'P' && p[1] == 'K' && p[2] == 0x03 && p[3] == 0x04) {
        std::vector<ZipEntry> entries;
        if (ReadZipCentralDirectory(p, size, entries)) {
            for (const auto& nameCand : {"thumb.png", "doc_thumbnail.png", "thumbnail.png"}) {
                for (const auto& e : entries) {
                    if (_stricmp(e.name.c_str(), nameCand) == 0) {
                        std::vector<uint8_t> pngBytes;
                        if (ExtractZipEntry(p, size, e, pngBytes)) {
                            if (SUCCEEDED(DecodeWicImage(pngBytes.data(), pngBytes.size(), reqW, reqH, outBitmap))) {
                                return true;
                            }
                        }
                    }
                }
            }
        }
    }

    // 2. Binary native SKP format: Look for PNG signature in first 4MB
    static const uint8_t kPngMagic[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
    size_t scanLimit = (std::min)(size, (size_t)4 * 1024 * 1024);

    for (size_t i = 0; i + 8 <= scanLimit; ++i) {
        if (memcmp(p + i, kPngMagic, 8) == 0) {
            // Find IEND chunk
            for (size_t j = i + 8; j + 8 <= size && j - i < 2 * 1024 * 1024; ++j) {
                if (p[j] == 'I' && p[j + 1] == 'E' && p[j + 2] == 'N' && p[j + 3] == 'D') {
                    size_t pngEnd = j + 8; // IEND + 4 bytes CRC
                    size_t pngLen = pngEnd - i;
                    if (SUCCEEDED(DecodeWicImage(p + i, pngLen, reqW, reqH, outBitmap))) {
                        return true;
                    }
                    break;
                }
            }
        }
    }

    return false;
}

} // namespace

HRESULT RenderSkpStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!stream || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;
    std::vector<uint8_t> buf;
    if (!ReadSourceBytes(nullptr, stream, buf)) return E_FAIL;
    return ExtractSkpPreview(buf.data(), buf.size(), width, height, outBitmap) ? S_OK : E_FAIL;
}

HRESULT RenderSkpToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!filePath || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;
    std::vector<uint8_t> buf;
    if (!ReadSourceBytes(filePath, nullptr, buf)) return E_FAIL;
    return ExtractSkpPreview(buf.data(), buf.size(), width, height, outBitmap) ? S_OK : E_FAIL;
}

HRESULT RenderSkpStreamToWindow(IStream* stream, HWND hwnd) {
    if (!stream || !IsWindow(hwnd)) return E_INVALIDARG;

    RECT rc{};
    GetClientRect(hwnd, &rc);
    UINT width = (UINT)(std::max)(1L, rc.right - rc.left);
    UINT height = (UINT)(std::max)(1L, rc.bottom - rc.top);

    HBITMAP bitmap = nullptr;
    HRESULT hr = RenderSkpStreamToBitmap(stream, width, height, &bitmap);
    if (FAILED(hr)) return hr;

    HDC windowDc = GetDC(hwnd);
    HDC memoryDc = CreateCompatibleDC(windowDc);
    HGDIOBJ old = SelectObject(memoryDc, bitmap);

    BITMAP bm{};
    GetObjectW(bitmap, sizeof(bm), &bm);

    HBRUSH bgBrush = CreateSolidBrush(IsHostDarkMode() ? RGB(32, 32, 32) : RGB(243, 243, 243));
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

HRESULT RenderSkpToWindow(const wchar_t* filePath, HWND hwnd) {
    if (!filePath || !IsWindow(hwnd)) return E_INVALIDARG;
    ComPtr<IStream> stream;
    HRESULT hr = SHCreateStreamOnFileEx(filePath, STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL, FALSE,
                                        nullptr, &stream);
    if (FAILED(hr)) return hr;
    return RenderSkpStreamToWindow(stream.Get(), hwnd);
}
