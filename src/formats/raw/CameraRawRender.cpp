// SPDX-License-Identifier: MIT
// CameraRawRender.cpp: ShellThumbs thumbnail and preview renderer for raw formats.
#include "CameraRawRender.h"
#include <windows.h>
#include <wincodec.h>
#include <shlwapi.h>
#include <wrl/client.h>
#include <vector>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include "vc5_decoder.h"

#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "third_party/gpr_vc5/build/Release/vc5_decoder.lib")

using Microsoft::WRL::ComPtr;

namespace ShellThumbs {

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

// Helper: Decode WIC image memory buffer to HBITMAP with aspect-fit downsampling
HRESULT DecodeWicImageMemory(const uint8_t* data, size_t size, UINT reqWidth, UINT reqHeight, HBITMAP* outBitmap) {
    if (!data || !size || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;

    ComPtr<IWICImagingFactory> factory;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
    if (FAILED(hr)) return hr;

    ComPtr<IWICStream> wicStream;
    hr = factory->CreateStream(&wicStream);
    if (FAILED(hr)) return hr;

    hr = wicStream->InitializeFromMemory(const_cast<BYTE*>(data), static_cast<DWORD>(size));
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
        float scale = (std::min)(static_cast<float>(reqWidth) / origW, static_cast<float>(reqHeight) / origH);
        UINT targetW = (std::max)(1U, static_cast<UINT>(origW * scale));
        UINT targetH = (std::max)(1U, static_cast<UINT>(origH * scale));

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
    bi.bmiHeader.biWidth = static_cast<LONG>(finalW);
    bi.bmiHeader.biHeight = -static_cast<LONG>(finalH); // top-down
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
        hr = converter->CopyPixels(nullptr, stride, bufferSize, static_cast<BYTE*>(bits));
        if (SUCCEEDED(hr)) {
            *outBitmap = hBmp;
            return S_OK;
        }
        DeleteObject(hBmp);
    }
    return E_FAIL;
}

// Read up to maxBytes from an IStream into a vector
bool ReadStreamPrefix(IStream* stream, size_t maxBytes, std::vector<uint8_t>& out) {
    if (!stream) return false;
    LARGE_INTEGER zero{};
    stream->Seek(zero, STREAM_SEEK_SET, nullptr);

    STATSTG stat{};
    size_t toRead = maxBytes;
    if (SUCCEEDED(stream->Stat(&stat, STATFLAG_NONAME)) && stat.cbSize.QuadPart > 0) {
        toRead = (std::min)(toRead, static_cast<size_t>(stat.cbSize.QuadPart));
    }

    out.resize(toRead);
    ULONG bytesRead = 0;
    HRESULT hr = stream->Read(out.data(), static_cast<ULONG>(toRead), &bytesRead);
    out.resize(bytesRead);
    return SUCCEEDED(hr) && !out.empty();
}

// High-speed Embedded JPEG Extractor:
// Camera RAW files (CR2, CR3, NEF, ARW, DNG, ORF, RW2, PEF, RAF, SRF, SRW, 3FR, IIQ, X3F, MOS, NRW, SR2, FFF, etc.)
// embed pre-rendered JPEGs produced by the in-camera DSP with optimal color curves.
bool ExtractAndDecodeEmbeddedJpeg(const uint8_t* data, size_t size, UINT reqWidth, UINT reqHeight, HBITMAP* outBitmap) {
    if (!data || size < 64 || !outBitmap) return false;

    struct JpegCandidate {
        size_t offset{0};
        size_t length{0};
        bool walked{false};
    };
    std::vector<JpegCandidate> candidates;

    // Scan for JPEG SOI marker (\xFF\xD8\xFF) and walk JPEG segments properly
    // so embedded EXIF APP1 thumbnails do not prematurely terminate the outer JPEG.
    for (size_t i = 0; i + 4 < size; ++i) {
        if (data[i] == 0xFF && data[i + 1] == 0xD8 && data[i + 2] == 0xFF) {
            size_t pos = i + 2;
            size_t foundEnd = 0;
            bool walkedMarkers = false;

            while (pos + 4 <= size) {
                if (data[pos] != 0xFF) break;
                uint8_t marker = data[pos + 1];
                if (marker == 0xFF) {
                    ++pos;
                    continue;
                }
                if (marker == 0xDA) { // SOS (Start of Scan): scan entropy data for real EOI
                    walkedMarkers = true;
                    for (size_t j = pos + 2; j + 1 < size && j - i < 32 * 1024 * 1024; ++j) {
                        if (data[j] == 0xFF && data[j + 1] == 0xD9) {
                            foundEnd = j + 2;
                            break;
                        }
                    }
                    break;
                }
                if (marker == 0xD9) {
                    foundEnd = pos + 2;
                    break;
                }
                if (marker == 0xD8 || marker == 0x01 || (marker >= 0xD0 && marker <= 0xD7)) {
                    pos += 2;
                    continue;
                }
                uint16_t segLen = (uint16_t)((data[pos + 2] << 8) | data[pos + 3]);
                if (segLen < 2 || pos + 2 + segLen > size) break;
                // Skip lossless / arithmetic / non-RGB-or-Grayscale SOF frames (e.g. Leaf .mos SOF3 sensor data)
                if ((marker >= 0xC3 && marker <= 0xCF && marker != 0xC4 && marker != 0xC8 && marker != 0xCC) ||
                    ((marker == 0xC0 || marker == 0xC1 || marker == 0xC2) && segLen >= 8 && data[pos + 9] != 1 &&
                     data[pos + 9] != 3)) {
                    foundEnd = 0;
                    walkedMarkers = true;
                    break;
                }
                pos += 2 + segLen;
            }

            if (!walkedMarkers && foundEnd == 0) {
                // Fallback raw scan if marker structure is non-standard
                for (size_t j = i + 4; j + 1 < size && j - i < 32 * 1024 * 1024; ++j) {
                    if (data[j] == 0xFF && data[j + 1] == 0xD9) {
                        foundEnd = j + 2;
                        break;
                    }
                }
            }

            if (foundEnd > i && (foundEnd - i) >= 512) {
                candidates.push_back({i, foundEnd - i, walkedMarkers});
                if (walkedMarkers) {
                    i = foundEnd - 1;
                }
            }
        }
        if (candidates.size() >= 32) break; // Plenty of candidates found
    }

    // Secondary scan: Some raw formats (e.g. older Hasselblad, Sigma X3F, CRW) have slight marker variations
    if (candidates.empty()) {
        for (size_t i = 0; i + 2 < size; ++i) {
            if (data[i] == 0xFF && data[i + 1] == 0xD8) {
                for (size_t j = i + 2; j + 1 < size && j - i < 16 * 1024 * 1024; ++j) {
                    if (data[j] == 0xFF && data[j + 1] == 0xD9) {
                        size_t len = (j + 2) - i;
                        if (len >= 1024) {
                            candidates.push_back({i, len, false});
                            i = j + 1;
                            break;
                        }
                    }
                }
            }
            if (candidates.size() >= 8) break;
        }
    }

    if (candidates.empty()) return false;

    // Prefer valid walked-marker JPEGs over heuristic raw-scan candidates, then largest first
    std::sort(candidates.begin(), candidates.end(), [](const JpegCandidate& a, const JpegCandidate& b) {
        if (a.walked != b.walked) return a.walked > b.walked;
        return a.length > b.length;
    });

    for (const auto& cand : candidates) {
        if (SUCCEEDED(DecodeWicImageMemory(data + cand.offset, cand.length, reqWidth, reqHeight, outBitmap))) {
            return true;
        }
    }
    return false;
}

// Fast TIFF Uncompressed RGB IFD Extractor (handles .mef, .kdc, and TIFF-based RAWs without embedded JPEG)
bool ExtractTiffRgbPreview(const uint8_t* data, size_t size, UINT reqWidth, UINT reqHeight, HBITMAP* outBitmap) {
    if (!data || size < 16 || !outBitmap) return false;
    bool isBE = false;
    if (data[0] == 'I' && data[1] == 'I' && data[2] == 0x2A && data[3] == 0x00)
        isBE = false;
    else if (data[0] == 'M' && data[1] == 'M' && data[2] == 0x00 && data[3] == 0x2A)
        isBE = true;
    else
        return false;

    auto readU16 = [isBE](const uint8_t* p) -> uint16_t {
        return isBE ? (uint16_t)((p[0] << 8) | p[1]) : (uint16_t)(p[0] | (p[1] << 8));
    };
    auto readU32 = [isBE](const uint8_t* p) -> uint32_t {
        return isBE ? ((uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3])
                    : ((uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24);
    };

    uint32_t bestW = 0, bestH = 0;
    std::vector<uint32_t> bestStripOffs, bestStripBcs;

    std::vector<uint32_t> queue;
    std::vector<uint32_t> visited;
    queue.push_back(readU32(data + 4));

    while (!queue.empty() && visited.size() < 64) {
        uint32_t off = queue.back();
        queue.pop_back();
        if (off == 0 || (uint64_t)off + 2 > size) continue;
        if (std::find(visited.begin(), visited.end(), off) != visited.end()) continue;
        visited.push_back(off);

        uint16_t n = readU16(data + off);
        if ((size_t)off + 2 + (size_t)n * 12 + 4 > size) continue;

        uint32_t w = 0, h = 0, comp = 0, photo = 0, spp = 0, bpsVal = 0, bpsCnt = 0;
        uint32_t stripOffCnt = 0, stripOffVal = 0, stripBcCnt = 0, stripBcVal = 0;
        for (uint16_t i = 0; i < n; ++i) {
            const uint8_t* e = data + off + 2 + i * 12;
            uint16_t tag = readU16(e);
            uint16_t typ = readU16(e + 2);
            uint32_t cnt = readU32(e + 4);
            uint32_t val = (typ == 3 && cnt == 1) ? readU16(e + 8) : readU32(e + 8);
            switch (tag) {
            case 256:
                w = val;
                break;
            case 257:
                h = val;
                break;
            case 258:
                bpsCnt = cnt;
                bpsVal = val;
                break;
            case 259:
                comp = val;
                break;
            case 262:
                photo = val;
                break;
            case 273:
                stripOffCnt = cnt;
                stripOffVal = val;
                break;
            case 277:
                spp = val;
                break;
            case 279:
                stripBcCnt = cnt;
                stripBcVal = val;
                break;
            case 330:
                if (cnt == 1)
                    queue.push_back(val);
                else if (val + (size_t)cnt * 4 <= size) {
                    for (uint32_t j = 0; j < cnt && j < 16; ++j)
                        queue.push_back(readU32(data + val + j * 4));
                }
                break;
            }
        }
        uint32_t nextIfd = readU32(data + off + 2 + (size_t)n * 12);
        if (nextIfd) queue.push_back(nextIfd);

        bool bpsOk = (bpsCnt == 1 && bpsVal == 8);
        if (bpsCnt == 3 && (uint64_t)bpsVal + 6 <= size) {
            bpsOk = (readU16(data + bpsVal) == 8 && readU16(data + bpsVal + 2) == 8 && readU16(data + bpsVal + 4) == 8);
        }
        if (comp == 1 && photo == 2 && spp == 3 && bpsOk && w > 0 && h > 0 && w <= 8192 && h <= 8192 &&
            stripOffCnt > 0 && stripOffCnt == stripBcCnt) {
            if ((uint64_t)w * h > (uint64_t)bestW * bestH) {
                std::vector<uint32_t> offs, bcs;
                if (stripOffCnt == 1) {
                    offs.push_back(stripOffVal);
                    bcs.push_back(stripBcVal);
                } else if (stripOffVal + (size_t)stripOffCnt * 4 <= size &&
                           stripBcVal + (size_t)stripBcCnt * 4 <= size) {
                    for (uint32_t j = 0; j < stripOffCnt; ++j) {
                        offs.push_back(readU32(data + stripOffVal + j * 4));
                        bcs.push_back(readU32(data + stripBcVal + j * 4));
                    }
                }
                size_t totalBytes = 0;
                bool valid = !offs.empty();
                for (size_t j = 0; j < offs.size(); ++j) {
                    if ((uint64_t)offs[j] + bcs[j] > size) {
                        valid = false;
                        break;
                    }
                    totalBytes += bcs[j];
                }
                if (valid && totalBytes >= (size_t)w * h * 3) {
                    bestW = w;
                    bestH = h;
                    bestStripOffs = std::move(offs);
                    bestStripBcs = std::move(bcs);
                }
            }
        }
    }

    if (bestW == 0 || bestH == 0) return false;

    std::vector<uint8_t> rgb;
    rgb.reserve((size_t)bestW * bestH * 3);
    for (size_t j = 0; j < bestStripOffs.size(); ++j) {
        rgb.insert(rgb.end(), data + bestStripOffs[j], data + bestStripOffs[j] + bestStripBcs[j]);
    }
    if (rgb.size() < (size_t)bestW * bestH * 3) return false;

    UINT targetW = bestW, targetH = bestH;
    if (reqWidth > 0 && reqHeight > 0 && (bestW > reqWidth || bestH > reqHeight)) {
        float scale = (std::min)((float)reqWidth / bestW, (float)reqHeight / bestH);
        targetW = (std::max)(1U, (UINT)(bestW * scale));
        targetH = (std::max)(1U, (UINT)(bestH * scale));
    }

    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = (LONG)bestW;
    bi.bmiHeader.biHeight = -(LONG)bestH;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    void* srcBits = nullptr;
    HDC screenDC = GetDC(nullptr);
    HBITMAP srcBmp = CreateDIBSection(screenDC, &bi, DIB_RGB_COLORS, &srcBits, nullptr, 0);
    if (!srcBmp || !srcBits) {
        if (srcBmp) DeleteObject(srcBmp);
        ReleaseDC(nullptr, screenDC);
        return false;
    }

    uint8_t* dst = (uint8_t*)srcBits;
    size_t pxCount = (size_t)bestW * bestH;
    for (size_t i = 0; i < pxCount; ++i) {
        dst[i * 4 + 0] = rgb[i * 3 + 2]; // B
        dst[i * 4 + 1] = rgb[i * 3 + 1]; // G
        dst[i * 4 + 2] = rgb[i * 3 + 0]; // R
        dst[i * 4 + 3] = 255;
    }

    if (targetW == bestW && targetH == bestH) {
        ReleaseDC(nullptr, screenDC);
        *outBitmap = srcBmp;
        return true;
    }

    BITMAPINFO dstBi = bi;
    dstBi.bmiHeader.biWidth = (LONG)targetW;
    dstBi.bmiHeader.biHeight = -(LONG)targetH;
    void* dstBits = nullptr;
    HBITMAP dstBmp = CreateDIBSection(screenDC, &dstBi, DIB_RGB_COLORS, &dstBits, nullptr, 0);
    if (dstBmp) {
        HDC srcDC = CreateCompatibleDC(screenDC);
        HDC dstDC = CreateCompatibleDC(screenDC);
        HGDIOBJ oldS = SelectObject(srcDC, srcBmp);
        HGDIOBJ oldD = SelectObject(dstDC, dstBmp);
        SetStretchBltMode(dstDC, HALFTONE);
        StretchBlt(dstDC, 0, 0, (int)targetW, (int)targetH, srcDC, 0, 0, (int)bestW, (int)bestH, SRCCOPY);
        SelectObject(srcDC, oldS);
        SelectObject(dstDC, oldD);
        DeleteDC(srcDC);
        DeleteDC(dstDC);
        DeleteObject(srcBmp);
        ReleaseDC(nullptr, screenDC);
        *outBitmap = dstBmp;
        return true;
    }

    ReleaseDC(nullptr, screenDC);
    *outBitmap = srcBmp;
    return true;
}

// Fallback: Use WIC directly on the full IStream (supports Microsoft Raw Image Decoder)
HRESULT DecodeViaWicStream(IStream* stream, UINT reqWidth, UINT reqHeight, HBITMAP* outBitmap) {
    if (!stream || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;

    LARGE_INTEGER zero{};
    stream->Seek(zero, STREAM_SEEK_SET, nullptr);

    ComPtr<IWICImagingFactory> factory;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
    if (FAILED(hr)) return hr;

    ComPtr<IWICBitmapDecoder> decoder;
    hr = factory->CreateDecoderFromStream(stream, nullptr, WICDecodeMetadataCacheOnDemand, &decoder);
    if (FAILED(hr)) return hr;

    ComPtr<IWICBitmapFrameDecode> frame;
    hr = decoder->GetFrame(0, &frame);
    if (FAILED(hr)) return hr;

    UINT origW = 0, origH = 0;
    frame->GetSize(&origW, &origH);
    if (!origW || !origH) return E_FAIL;

    ComPtr<IWICBitmapSource> source = frame;

    if (reqWidth > 0 && reqHeight > 0 && (origW > reqWidth || origH > reqHeight)) {
        float scale = (std::min)(static_cast<float>(reqWidth) / origW, static_cast<float>(reqHeight) / origH);
        UINT targetW = (std::max)(1U, static_cast<UINT>(origW * scale));
        UINT targetH = (std::max)(1U, static_cast<UINT>(origH * scale));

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
    bi.bmiHeader.biWidth = static_cast<LONG>(finalW);
    bi.bmiHeader.biHeight = -static_cast<LONG>(finalH);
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
        hr = converter->CopyPixels(nullptr, stride, bufferSize, static_cast<BYTE*>(bits));
        if (SUCCEEDED(hr)) {
            *outBitmap = hBmp;
            return S_OK;
        }
        DeleteObject(hBmp);
    }
    return E_FAIL;
}

// GoPro .gpr VC-5 (CineForm) RAW Extractor
bool ExtractGprVc5Preview(const uint8_t* data, size_t size, UINT reqWidth, UINT reqHeight, HBITMAP* outBitmap) {
    if (!data || size < 16 || !outBitmap) return false;
    if (!(data[0] == 'I' && data[1] == 'I' && data[2] == 0x2A && data[3] == 0x00)) return false;

    auto readU16 = [](const uint8_t* p) -> uint16_t { return static_cast<uint16_t>(p[0] | (p[1] << 8)); };
    auto readU32 = [](const uint8_t* p) -> uint32_t {
        return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16) |
               (static_cast<uint32_t>(p[3]) << 24);
    };

    uint32_t ifdOff = readU32(data + 4);
    if (ifdOff == 0 || (uint64_t)ifdOff + 2 > size) return false;
    uint16_t n = readU16(data + ifdOff);
    if (static_cast<size_t>(ifdOff) + 2 + static_cast<size_t>(n) * 12 + 4 > size) return false;

    uint32_t comp = 0, photo = 0;
    uint32_t stripOffCnt = 0, stripOffVal = 0, stripBcCnt = 0, stripBcVal = 0;
    uint32_t tileOffCnt = 0, tileOffVal = 0, tileBcCnt = 0, tileBcVal = 0;

    for (uint16_t i = 0; i < n; ++i) {
        const uint8_t* e = data + ifdOff + 2 + i * 12;
        uint16_t tag = readU16(e);
        uint16_t typ = readU16(e + 2);
        uint32_t cnt = readU32(e + 4);
        uint32_t val = (typ == 3 && cnt == 1) ? readU16(e + 8) : readU32(e + 8);
        switch (tag) {
        case 259:
            comp = val;
            break;
        case 262:
            photo = val;
            break;
        case 273:
            stripOffCnt = cnt;
            stripOffVal = val;
            break;
        case 279:
            stripBcCnt = cnt;
            stripBcVal = val;
            break;
        case 324:
            tileOffCnt = cnt;
            tileOffVal = val;
            break;
        case 325:
            tileBcCnt = cnt;
            tileBcVal = val;
            break;
        }
    }

    if (comp != 9 || photo != 32803) return false;

    uint32_t dataOff = 0, dataLen = 0;
    if (stripOffCnt == 1 && stripBcCnt == 1) {
        dataOff = stripOffVal;
        dataLen = stripBcVal;
    } else if (tileOffCnt == 1 && tileBcCnt == 1) {
        dataOff = tileOffVal;
        dataLen = tileBcVal;
    } else {
        return false;
    }

    if (dataOff == 0 || dataLen == 0 || static_cast<uint64_t>(dataOff) + dataLen > size) return false;

    vc5_decoder_parameters params{};
    vc5_decoder_parameters_set_default(&params);
    params.mem_alloc = std::malloc;
    params.mem_free = std::free;
    params.rgb_resolution = GPR_RGB_RESOLUTION_QUARTER;
    params.rgb_bits = 8;

    gpr_buffer vc5Buf{};
    vc5Buf.buffer = const_cast<uint8_t*>(data + dataOff);
    vc5Buf.size = dataLen;

    gpr_rgb_buffer rgbBuf{};
    if (vc5_decoder_process(&params, &vc5Buf, nullptr, &rgbBuf) != 0 || !rgbBuf.buffer || rgbBuf.width == 0 ||
        rgbBuf.height == 0) {
        if (rgbBuf.buffer) std::free(rgbBuf.buffer);
        return false;
    }

    UINT srcW = static_cast<UINT>(rgbBuf.width);
    UINT srcH = static_cast<UINT>(rgbBuf.height);
    UINT dstW = srcW, dstH = srcH;
    if (reqWidth > 0 && reqHeight > 0 && (srcW > reqWidth || srcH > reqHeight)) {
        float scale = (std::min)(static_cast<float>(reqWidth) / srcW, static_cast<float>(reqHeight) / srcH);
        dstW = (std::max)(1U, static_cast<UINT>(srcW * scale));
        dstH = (std::max)(1U, static_cast<UINT>(srcH * scale));
    }

    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = static_cast<LONG>(dstW);
    bi.bmiHeader.biHeight = -static_cast<LONG>(dstH);
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HDC screenDC = GetDC(nullptr);
    HBITMAP hBmp = CreateDIBSection(screenDC, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screenDC);

    if (hBmp && bits) {
        const uint8_t* src = static_cast<const uint8_t*>(rgbBuf.buffer);
        uint8_t* dst = static_cast<uint8_t*>(bits);
        size_t bpp = rgbBuf.size / (static_cast<size_t>(srcW) * srcH);
        if (bpp >= 3) {
            for (UINT y = 0; y < dstH; ++y) {
                UINT sy = (y * srcH) / dstH;
                for (UINT x = 0; x < dstW; ++x) {
                    UINT sx = (x * srcW) / dstW;
                    const uint8_t* p = src + (static_cast<size_t>(sy) * srcW + sx) * bpp;
                    uint8_t* q = dst + (static_cast<size_t>(y) * dstW + x) * 4;
                    q[0] = p[2]; // B
                    q[1] = p[1]; // G
                    q[2] = p[0]; // R
                    q[3] = 255;  // A
                }
            }
            *outBitmap = hBmp;
            std::free(rgbBuf.buffer);
            return true;
        }
        DeleteObject(hBmp);
    }

    std::free(rgbBuf.buffer);
    return false;
}

} // namespace

HRESULT RenderCameraRawStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!stream || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;

    // Step 1: Scan first 24MB for embedded preview JPEG (sub-millisecond path)
    std::vector<uint8_t> prefix;
    if (ReadStreamPrefix(stream, 24 * 1024 * 1024, prefix)) {
        if (ExtractAndDecodeEmbeddedJpeg(prefix.data(), prefix.size(), width, height, outBitmap)) {
            return S_OK;
        }
        if (ExtractTiffRgbPreview(prefix.data(), prefix.size(), width, height, outBitmap)) {
            return S_OK;
        }
        if (ExtractGprVc5Preview(prefix.data(), prefix.size(), width, height, outBitmap)) {
            return S_OK;
        }
    }

    // Step 2: Fallback to system WIC Camera RAW Decoder
    return DecodeViaWicStream(stream, width, height, outBitmap);
}

HRESULT RenderCameraRawToBitmap(LPCWSTR filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!filePath || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;

    ComPtr<IStream> stream;
    HRESULT hr = SHCreateStreamOnFileEx(filePath, STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL, FALSE,
                                        nullptr, &stream);
    if (FAILED(hr)) return hr;

    return RenderCameraRawStreamToBitmap(stream.Get(), width, height, outBitmap);
}

HRESULT RenderCameraRawStreamToWindow(IStream* stream, HWND hwnd) {
    if (!stream || !IsWindow(hwnd)) return E_INVALIDARG;
    RECT rc{};
    GetClientRect(hwnd, &rc);
    int width = rc.right - rc.left;
    int height = rc.bottom - rc.top;
    if (width <= 0 || height <= 0) return S_OK;

    HBITMAP bitmap = nullptr;
    HRESULT hr = RenderCameraRawStreamToBitmap(stream, static_cast<UINT>(width), static_cast<UINT>(height), &bitmap);
    if (FAILED(hr) || !bitmap) return hr;

    HDC windowDc = GetDC(hwnd);
    HDC memoryDc = CreateCompatibleDC(windowDc);
    HGDIOBJ old = SelectObject(memoryDc, bitmap);

    BITMAP bm{};
    GetObjectW(bitmap, sizeof(bm), &bm);

    HBRUSH bgBrush = CreateSolidBrush(IsHostDarkMode() ? RGB(32, 32, 32) : RGB(243, 243, 243));
    FillRect(windowDc, &rc, bgBrush);
    DeleteObject(bgBrush);

    float scale = (std::min)(static_cast<float>(width) / bm.bmWidth, static_cast<float>(height) / bm.bmHeight);
    int destW = static_cast<int>(bm.bmWidth * scale);
    int destH = static_cast<int>(bm.bmHeight * scale);
    int destX = (width - destW) / 2;
    int destY = (height - destH) / 2;

    SetStretchBltMode(windowDc, HALFTONE);
    StretchBlt(windowDc, destX, destY, destW, destH, memoryDc, 0, 0, bm.bmWidth, bm.bmHeight, SRCCOPY);

    SelectObject(memoryDc, old);
    DeleteDC(memoryDc);
    ReleaseDC(hwnd, windowDc);
    DeleteObject(bitmap);
    return S_OK;
}

HRESULT RenderCameraRawToWindow(LPCWSTR filePath, HWND hwnd) {
    if (!filePath || !IsWindow(hwnd)) return E_INVALIDARG;
    ComPtr<IStream> stream;
    HRESULT hr = SHCreateStreamOnFileEx(filePath, STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL, FALSE,
                                        nullptr, &stream);
    if (FAILED(hr)) return hr;

    return RenderCameraRawStreamToWindow(stream.Get(), hwnd);
}

// GoPro .gpr VC-5 (CineForm) RAW Extractor
bool ExtractGprVc5Preview(const uint8_t* data, size_t size, UINT reqWidth, UINT reqHeight, HBITMAP* outBitmap) {
    if (!data || size < 16 || !outBitmap) return false;
    if (!(data[0] == 'I' && data[1] == 'I' && data[2] == 0x2A && data[3] == 0x00)) return false;

    auto readU16 = [](const uint8_t* p) -> uint16_t { return static_cast<uint16_t>(p[0] | (p[1] << 8)); };
    auto readU32 = [](const uint8_t* p) -> uint32_t {
        return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16) |
               (static_cast<uint32_t>(p[3]) << 24);
    };

    uint32_t ifdOff = readU32(data + 4);
    if (ifdOff == 0 || (uint64_t)ifdOff + 2 > size) return false;
    uint16_t n = readU16(data + ifdOff);
    if (static_cast<size_t>(ifdOff) + 2 + static_cast<size_t>(n) * 12 + 4 > size) return false;

    uint32_t comp = 0, photo = 0;
    uint32_t stripOffCnt = 0, stripOffVal = 0, stripBcCnt = 0, stripBcVal = 0;
    uint32_t tileOffCnt = 0, tileOffVal = 0, tileBcCnt = 0, tileBcVal = 0;

    for (uint16_t i = 0; i < n; ++i) {
        const uint8_t* e = data + ifdOff + 2 + i * 12;
        uint16_t tag = readU16(e);
        uint16_t typ = readU16(e + 2);
        uint32_t cnt = readU32(e + 4);
        uint32_t val = (typ == 3 && cnt == 1) ? readU16(e + 8) : readU32(e + 8);
        switch (tag) {
        case 259:
            comp = val;
            break;
        case 262:
            photo = val;
            break;
        case 273:
            stripOffCnt = cnt;
            stripOffVal = val;
            break;
        case 279:
            stripBcCnt = cnt;
            stripBcVal = val;
            break;
        case 324:
            tileOffCnt = cnt;
            tileOffVal = val;
            break;
        case 325:
            tileBcCnt = cnt;
            tileBcVal = val;
            break;
        }
    }

    if (comp != 9 || photo != 32803) return false;

    uint32_t dataOff = 0, dataLen = 0;
    if (stripOffCnt == 1 && stripBcCnt == 1) {
        dataOff = stripOffVal;
        dataLen = stripBcVal;
    } else if (tileOffCnt == 1 && tileBcCnt == 1) {
        dataOff = tileOffVal;
        dataLen = tileBcVal;
    } else {
        return false;
    }

    if (dataOff == 0 || dataLen == 0 || static_cast<uint64_t>(dataOff) + dataLen > size) return false;

    vc5_decoder_parameters params{};
    vc5_decoder_parameters_set_default(&params);
    params.mem_alloc = std::malloc;
    params.mem_free = std::free;
    params.rgb_resolution = GPR_RGB_RESOLUTION_QUARTER;
    params.rgb_bits = 8;

    gpr_buffer vc5Buf{};
    vc5Buf.buffer = const_cast<uint8_t*>(data + dataOff);
    vc5Buf.size = dataLen;

    gpr_rgb_buffer rgbBuf{};
    if (vc5_decoder_process(&params, &vc5Buf, nullptr, &rgbBuf) != 0 || !rgbBuf.buffer || rgbBuf.width == 0 ||
        rgbBuf.height == 0) {
        if (rgbBuf.buffer) std::free(rgbBuf.buffer);
        return false;
    }

    UINT srcW = static_cast<UINT>(rgbBuf.width);
    UINT srcH = static_cast<UINT>(rgbBuf.height);
    UINT dstW = srcW, dstH = srcH;
    if (reqWidth > 0 && reqHeight > 0 && (srcW > reqWidth || srcH > reqHeight)) {
        float scale = (std::min)(static_cast<float>(reqWidth) / srcW, static_cast<float>(reqHeight) / srcH);
        dstW = (std::max)(1U, static_cast<UINT>(srcW * scale));
        dstH = (std::max)(1U, static_cast<UINT>(srcH * scale));
    }

    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = static_cast<LONG>(dstW);
    bi.bmiHeader.biHeight = -static_cast<LONG>(dstH);
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HDC screenDC = GetDC(nullptr);
    HBITMAP hBmp = CreateDIBSection(screenDC, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screenDC);

    if (hBmp && bits) {
        const uint8_t* src = static_cast<const uint8_t*>(rgbBuf.buffer);
        uint8_t* dst = static_cast<uint8_t*>(bits);
        size_t bpp = rgbBuf.size / (static_cast<size_t>(srcW) * srcH);
        if (bpp >= 3) {
            for (UINT y = 0; y < dstH; ++y) {
                UINT sy = (y * srcH) / dstH;
                for (UINT x = 0; x < dstW; ++x) {
                    UINT sx = (x * srcW) / dstW;
                    const uint8_t* p = src + (static_cast<size_t>(sy) * srcW + sx) * bpp;
                    uint8_t* q = dst + (static_cast<size_t>(y) * dstW + x) * 4;
                    q[0] = p[2]; // B
                    q[1] = p[1]; // G
                    q[2] = p[0]; // R
                    q[3] = 255;  // A
                }
            }
            *outBitmap = hBmp;
            std::free(rgbBuf.buffer);
            return true;
        }
        DeleteObject(hBmp);
    }

    std::free(rgbBuf.buffer);
    return false;
}

} // namespace ShellThumbs
