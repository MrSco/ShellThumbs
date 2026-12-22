// SPDX-License-Identifier: MIT
// MaxRender.cpp: ShellThumbs thumbnail and preview renderer for max formats.
#include "MaxRender.h"
#include <wincodec.h>
#include <shlwapi.h>
#include <wrl/client.h>
#include <vector>
#include <string>
#include <algorithm>
#include <cstdint>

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

// Extract DIB from raw byte buffer into BMP and decode
bool DecodeDibData(const uint8_t* dib, size_t dibSize, UINT reqW, UINT reqH, HBITMAP* outBitmap) {
    if (!dib || dibSize < sizeof(BITMAPINFOHEADER)) return false;

    const BITMAPINFOHEADER* bmi = (const BITMAPINFOHEADER*)dib;
    if (bmi->biSize != sizeof(BITMAPINFOHEADER)) return false;
    if (bmi->biWidth <= 0 || bmi->biHeight == 0) return false;

    LONG w = bmi->biWidth;
    LONG h = std::abs(bmi->biHeight);
    WORD bpp = bmi->biBitCount;

    size_t colorTableLen = 0;
    if (bpp <= 8) {
        colorTableLen = (bmi->biClrUsed > 0 ? bmi->biClrUsed : (1U << bpp)) * 4;
    } else if (bmi->biCompression == BI_BITFIELDS) {
        colorTableLen = 12;
    }

    size_t rowSize = ((size_t)w * (bpp / 8) + 3) / 4 * 4;
    size_t pixelBytes = rowSize * h;
    if (dibSize < sizeof(BITMAPINFOHEADER) + colorTableLen) return false;

    size_t availablePixels = (std::min)(pixelBytes, dibSize - (sizeof(BITMAPINFOHEADER) + colorTableLen));

    // Construct standard BMP in memory
    size_t bmpHeaderSize = 14;
    size_t totalBmpSize = bmpHeaderSize + sizeof(BITMAPINFOHEADER) + colorTableLen + availablePixels;
    std::vector<uint8_t> bmp(totalBmpSize);

    // BITMAPFILEHEADER
    bmp[0] = 'B';
    bmp[1] = 'M';
    *(uint32_t*)(bmp.data() + 2) = (uint32_t)totalBmpSize;
    *(uint32_t*)(bmp.data() + 6) = 0;
    *(uint32_t*)(bmp.data() + 10) = (uint32_t)(bmpHeaderSize + sizeof(BITMAPINFOHEADER) + colorTableLen);

    // Copy DIB info and pixels
    memcpy(bmp.data() + bmpHeaderSize, dib, sizeof(BITMAPINFOHEADER) + colorTableLen + availablePixels);

    return SUCCEEDED(DecodeWicImage(bmp.data(), bmp.size(), reqW, reqH, outBitmap));
}

bool ExtractMaxPreview(const uint8_t* p, size_t size, UINT reqW, UINT reqH, HBITMAP* outBitmap) {
    if (!p || size < 512 || !outBitmap) return false;
    *outBitmap = nullptr;

    // Check OLE Structured Storage signature: D0 CF 11 E0 A1 B1 1A E1
    static const uint8_t kOleSig[8] = {0xd0, 0xcf, 0x11, 0xe0, 0xa1, 0xb1, 0x1a, 0xe1};
    if (memcmp(p, kOleSig, 8) == 0) {
        uint16_t sectorShift = *(const uint16_t*)(p + 30);
        if (sectorShift >= 9 && sectorShift <= 14) {
            size_t sectorSize = (size_t)1 << sectorShift;
            uint32_t firstDirSector = *(const uint32_t*)(p + 48);

            // Read FAT sectors from header (offset 76..512)
            std::vector<uint32_t> fat;
            for (size_t i = 76; i + 4 <= 512; i += 4) {
                uint32_t sec = *(const uint32_t*)(p + i);
                if (sec == 0xFFFFFFFE || sec == 0xFFFFFFFF) break;
                size_t secOffset = (size_t)(sec + 1) * sectorSize;
                if (secOffset + sectorSize <= size) {
                    const uint32_t* entries = (const uint32_t*)(p + secOffset);
                    size_t count = sectorSize / 4;
                    fat.insert(fat.end(), entries, entries + count);
                }
            }

            // Read directory stream
            std::vector<uint8_t> dirData;
            uint32_t curDirSec = firstDirSector;
            while (curDirSec != 0xFFFFFFFE && curDirSec != 0xFFFFFFFF && curDirSec < fat.size() &&
                   dirData.size() < 4 * 1024 * 1024) {
                size_t secOffset = (size_t)(curDirSec + 1) * sectorSize;
                if (secOffset + sectorSize > size) break;
                dirData.insert(dirData.end(), p + secOffset, p + secOffset + sectorSize);
                curDirSec = fat[curDirSec];
            }

            // Search directory entries for SummaryInformation
            for (size_t pos = 0; pos + 128 <= dirData.size(); pos += 128) {
                const uint8_t* entry = dirData.data() + pos;
                uint16_t nameLen = *(const uint16_t*)(entry + 64);
                uint8_t entryType = entry[66];
                uint32_t startSec = *(const uint32_t*)(entry + 116);
                uint64_t streamSize = *(const uint64_t*)(entry + 120);

                if (nameLen > 2 && nameLen <= 64 && entryType == 2 && streamSize > 48 && streamSize < 50 * 1024 * 1024) {
                    std::wstring name((const wchar_t*)entry, nameLen / 2);
                    if (name.find(L"SummaryInformation") != std::wstring::npos) {
                        // Read SummaryInformation stream
                        std::vector<uint8_t> summaryData;
                        uint32_t sSec = startSec;
                        while (sSec != 0xFFFFFFFE && sSec != 0xFFFFFFFF && sSec < fat.size() &&
                               summaryData.size() < streamSize) {
                            size_t secOffset = (size_t)(sSec + 1) * sectorSize;
                            if (secOffset + sectorSize > size) break;
                            summaryData.insert(summaryData.end(), p + secOffset, p + secOffset + sectorSize);
                            sSec = fat[sSec];
                        }
                        if (summaryData.size() > streamSize) {
                            summaryData.resize((size_t)streamSize);
                        }

                        // Parse OLE Property Set
                        if (summaryData.size() >= 48) {
                            size_t secOffset = *(const uint32_t*)(summaryData.data() + 44);
                            if (secOffset + 8 <= summaryData.size()) {
                                uint32_t numProps = *(const uint32_t*)(summaryData.data() + secOffset + 4);
                                for (uint32_t pi = 0;
                                     pi < numProps && secOffset + 8 + ((size_t)pi + 1) * 8 <= summaryData.size(); ++pi) {
                                    uint32_t propId = *(const uint32_t*)(summaryData.data() + secOffset + 8 + pi * 8);
                                    uint32_t propOffset =
                                        *(const uint32_t*)(summaryData.data() + secOffset + 12 + pi * 8);

                                    if (propId == 17) { // PIDSI_THUMBNAIL
                                        size_t pStart = secOffset + propOffset;
                                        if (pStart + 16 <= summaryData.size()) {
                                            const uint8_t* propBytes = summaryData.data() + pStart;
                                            uint32_t propType = *(const uint32_t*)propBytes;
                                            if (propType == 71) { // VT_CF
                                                // Search for BITMAPINFOHEADER (biSize == 40) in thumbnail clipboard
                                                // bytes
                                                size_t rem = summaryData.size() - pStart;
                                                for (size_t off = 12;
                                                     off + sizeof(BITMAPINFOHEADER) <= rem && off < 256; ++off) {
                                                    const BITMAPINFOHEADER* bmi =
                                                        (const BITMAPINFOHEADER*)(propBytes + off);
                                                    if (bmi->biSize == 40 && bmi->biWidth > 0 && bmi->biHeight != 0 &&
                                                        bmi->biPlanes == 1 &&
                                                        (bmi->biBitCount == 16 || bmi->biBitCount == 24 ||
                                                         bmi->biBitCount == 32)) {
                                                        if (DecodeDibData(propBytes + off, rem - off, reqW, reqH,
                                                                          outBitmap)) {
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
            }
        }
    }

    // Fallback: fast scan for embedded PNG or JPEG images
    static const uint8_t kPngMagic[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
    size_t scanLimit = (std::min)(size, (size_t)8 * 1024 * 1024);

    for (size_t i = 0; i + 8 <= scanLimit; ++i) {
        if (memcmp(p + i, kPngMagic, 8) == 0) {
            for (size_t j = i + 8; j + 8 <= size && j - i < 4 * 1024 * 1024; ++j) {
                if (p[j] == 'I' && p[j + 1] == 'E' && p[j + 2] == 'N' && p[j + 3] == 'D') {
                    size_t pngEnd = j + 8;
                    if (SUCCEEDED(DecodeWicImage(p + i, pngEnd - i, reqW, reqH, outBitmap))) {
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

HRESULT RenderMaxStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!stream || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;
    std::vector<uint8_t> buf;
    if (!ReadSourceBytes(nullptr, stream, buf)) return E_FAIL;
    return ExtractMaxPreview(buf.data(), buf.size(), width, height, outBitmap) ? S_OK : E_FAIL;
}

HRESULT RenderMaxToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!filePath || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;
    std::vector<uint8_t> buf;
    if (!ReadSourceBytes(filePath, nullptr, buf)) return E_FAIL;
    return ExtractMaxPreview(buf.data(), buf.size(), width, height, outBitmap) ? S_OK : E_FAIL;
}

HRESULT RenderMaxStreamToWindow(IStream* stream, HWND hwnd) {
    if (!stream || !IsWindow(hwnd)) return E_INVALIDARG;

    RECT rc{};
    GetClientRect(hwnd, &rc);
    UINT width = (UINT)(std::max)(1L, rc.right - rc.left);
    UINT height = (UINT)(std::max)(1L, rc.bottom - rc.top);

    HBITMAP bitmap = nullptr;
    HRESULT hr = RenderMaxStreamToBitmap(stream, width, height, &bitmap);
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

HRESULT RenderMaxToWindow(const wchar_t* filePath, HWND hwnd) {
    if (!filePath || !IsWindow(hwnd)) return E_INVALIDARG;
    ComPtr<IStream> stream;
    HRESULT hr = SHCreateStreamOnFileEx(filePath, STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL, FALSE,
                                        nullptr, &stream);
    if (FAILED(hr)) return hr;
    return RenderMaxStreamToWindow(stream.Get(), hwnd);
}
