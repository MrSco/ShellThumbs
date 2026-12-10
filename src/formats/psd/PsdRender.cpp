// SPDX-License-Identifier: MIT
// PsdRender.cpp: ShellThumbs thumbnail and preview renderer for psd formats.
#include "PsdRender.h"
#include <windows.h>
#include <wincodec.h>
#include <shlwapi.h>
#include <wrl/client.h>
#include <vector>
#include <algorithm>
#include <cmath>

#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")

using Microsoft::WRL::ComPtr;

namespace {

static inline UINT32 ReadBE32(const BYTE* p) {
    return ((UINT32)p[0] << 24) | ((UINT32)p[1] << 16) | ((UINT32)p[2] << 8) | (UINT32)p[3];
}

static inline UINT16 ReadBE16(const BYTE* p) {
    return ((UINT16)p[0] << 8) | (UINT16)p[1];
}

static inline UINT64 ReadBE64(const BYTE* p) {
    return ((UINT64)ReadBE32(p) << 32) | ReadBE32(p + 4);
}

// ─────────────────────────────────────────────────────────────────────────────
// 1. High-speed Embedded JPEG Thumbnail Extraction (Photoshop 5.0+ Resource 1036)
// ─────────────────────────────────────────────────────────────────────────────
static HRESULT ExtractPsdJpegThumbnail(IStream* stream, std::vector<BYTE>& jpegBytes) {
    if (!stream) return E_INVALIDARG;

    STATSTG stat{};
    if (FAILED(stream->Stat(&stat, STATFLAG_NONAME)) || stat.cbSize.QuadPart < 30) {
        return E_FAIL;
    }
    const ULONGLONG totalSize = stat.cbSize.QuadPart;

    LARGE_INTEGER zero{};
    stream->Seek(zero, STREAM_SEEK_SET, nullptr);

    // Read header (26 bytes)
    BYTE header[26];
    ULONG read = 0;
    if (FAILED(stream->Read(header, 26, &read)) || read < 26) return E_FAIL;

    // Check signature: '8BPS' (PSD) or '8BPB' (PSB)
    if (header[0] != '8' || header[1] != 'B' || header[2] != 'P' || (header[3] != 'S' && header[3] != 'B')) {
        return E_FAIL;
    }

    // Color mode data section length
    BYTE lenBuf[4];
    if (FAILED(stream->Read(lenBuf, 4, &read)) || read < 4) return E_FAIL;
    UINT32 colorModeLen = ReadBE32(lenBuf);
    if (colorModeLen > 0) {
        LARGE_INTEGER offset{};
        offset.QuadPart = colorModeLen;
        if (FAILED(stream->Seek(offset, STREAM_SEEK_CUR, nullptr))) return E_FAIL;
    }

    // Image resources section length
    if (FAILED(stream->Read(lenBuf, 4, &read)) || read < 4) return E_FAIL;
    UINT32 imgResLen = ReadBE32(lenBuf);
    if (imgResLen < 12) return E_FAIL;

    ULARGE_INTEGER posNow{};
    LARGE_INTEGER curZero{};
    if (FAILED(stream->Seek(curZero, STREAM_SEEK_CUR, &posNow))) return E_FAIL;

    ULONGLONG endRes = posNow.QuadPart + imgResLen;
    if (endRes > totalSize) endRes = totalSize;

    while (true) {
        ULARGE_INTEGER currentPos{};
        if (FAILED(stream->Seek(curZero, STREAM_SEEK_CUR, &currentPos))) break;
        if (currentPos.QuadPart + 12 > endRes) break;

        BYTE resHeader[4];
        if (FAILED(stream->Read(resHeader, 4, &read)) || read < 4) break;
        if (resHeader[0] != '8' || resHeader[1] != 'B' || resHeader[2] != 'I' || resHeader[3] != 'M') {
            break;
        }

        BYTE idBuf[2];
        if (FAILED(stream->Read(idBuf, 2, &read)) || read < 2) break;
        UINT16 resId = ReadBE16(idBuf);

        // Pascal string name (padded to 2 bytes)
        BYTE nameLen = 0;
        if (FAILED(stream->Read(&nameLen, 1, &read)) || read < 1) break;
        if (nameLen > 0) {
            LARGE_INTEGER skip{};
            skip.QuadPart = nameLen;
            stream->Seek(skip, STREAM_SEEK_CUR, nullptr);
        }
        if ((nameLen + 1) % 2 != 0) {
            LARGE_INTEGER pad{};
            pad.QuadPart = 1;
            stream->Seek(pad, STREAM_SEEK_CUR, nullptr);
        }

        BYTE dataSizeBuf[4];
        if (FAILED(stream->Read(dataSizeBuf, 4, &read)) || read < 4) break;
        UINT32 dataSize = ReadBE32(dataSizeBuf);

        ULARGE_INTEGER dataStartPos{};
        if (FAILED(stream->Seek(curZero, STREAM_SEEK_CUR, &dataStartPos))) break;

        ULONGLONG nextResPos = dataStartPos.QuadPart + dataSize + (dataSize % 2 != 0 ? 1 : 0);

        // Thumbnail resource ID 1036 (0x040C) = Photoshop 5.0+ JFIF Thumbnail
        if (resId == 1036 && dataSize > 28 && dataSize <= 32 * 1024 * 1024) {
            BYTE thumbHeader[28];
            if (SUCCEEDED(stream->Read(thumbHeader, 28, &read)) && read == 28) {
                UINT32 format = ReadBE32(thumbHeader); // 1 = kJpegRGB, 0 = kRawRGB
                if (format == 1) {
                    UINT32 jpegSize = dataSize - 28;
                    if (jpegSize >= 4 && jpegSize <= 32 * 1024 * 1024) {
                        BYTE soi[2];
                        if (SUCCEEDED(stream->Read(soi, 2, &read)) && read == 2) {
                            if (soi[0] == 0xFF && soi[1] == 0xD8) { // JPEG SOI marker
                                jpegBytes.resize(jpegSize);
                                jpegBytes[0] = 0xFF;
                                jpegBytes[1] = 0xD8;
                                ULONG remRead = 0;
                                if (SUCCEEDED(stream->Read(jpegBytes.data() + 2, jpegSize - 2, &remRead)) &&
                                    remRead == jpegSize - 2) {
                                    return S_OK;
                                }
                            }
                        }
                    }
                }
            }
        }

        // Advance accurately to next resource block
        LARGE_INTEGER seekNext{};
        seekNext.QuadPart = nextResPos;
        if (FAILED(stream->Seek(seekNext, STREAM_SEEK_SET, nullptr))) break;
    }

    return E_FAIL;
}

// ─────────────────────────────────────────────────────────────────────────────
// 2. Fallback PSD Composite Image Decoder (Supports PackBits RLE & Raw)
// ─────────────────────────────────────────────────────────────────────────────
static HRESULT DecodePsdCompositeToBitmap(IStream* stream, UINT reqWidth, UINT reqHeight, HBITMAP* outBitmap) {
    if (!stream || !outBitmap) return E_INVALIDARG;

    LARGE_INTEGER zero{};
    stream->Seek(zero, STREAM_SEEK_SET, nullptr);

    BYTE header[26];
    ULONG read = 0;
    if (FAILED(stream->Read(header, 26, &read)) || read < 26) return E_FAIL;

    if (header[0] != '8' || header[1] != 'B' || header[2] != 'P') return E_FAIL;
    bool isPsb = (header[3] == 'B');
    if (!isPsb && header[3] != 'S') return E_FAIL;

    UINT16 version = ReadBE16(header + 4);
    if (version != 1 && version != 2) return E_FAIL;

    UINT16 channels = ReadBE16(header + 12);
    UINT32 height = ReadBE32(header + 14);
    UINT32 width = ReadBE32(header + 18);
    UINT16 depth = ReadBE16(header + 22);
    UINT16 colorMode = ReadBE16(header + 24);

    if (width == 0 || height == 0 || width > 30000 || height > 30000 || channels == 0) {
        return E_FAIL;
    }
    if (depth != 8 && depth != 16) {
        return E_FAIL;
    }

    // Skip Color Mode Data
    BYTE len4[4];
    if (FAILED(stream->Read(len4, 4, &read)) || read < 4) return E_FAIL;
    UINT32 colorModeLen = ReadBE32(len4);
    if (colorModeLen > 0) {
        LARGE_INTEGER skip{};
        skip.QuadPart = colorModeLen;
        if (FAILED(stream->Seek(skip, STREAM_SEEK_CUR, nullptr))) return E_FAIL;
    }

    // Skip Image Resources
    if (FAILED(stream->Read(len4, 4, &read)) || read < 4) return E_FAIL;
    UINT32 imgResLen = ReadBE32(len4);
    if (imgResLen > 0) {
        LARGE_INTEGER skip{};
        skip.QuadPart = imgResLen;
        if (FAILED(stream->Seek(skip, STREAM_SEEK_CUR, nullptr))) return E_FAIL;
    }

    // Skip Layer and Mask Information
    if (isPsb) {
        BYTE len8[8];
        if (FAILED(stream->Read(len8, 8, &read)) || read < 8) return E_FAIL;
        UINT64 layerMaskLen = ReadBE64(len8);
        if (layerMaskLen > 0) {
            LARGE_INTEGER skip{};
            skip.QuadPart = (LONGLONG)layerMaskLen;
            if (FAILED(stream->Seek(skip, STREAM_SEEK_CUR, nullptr))) return E_FAIL;
        }
    } else {
        if (FAILED(stream->Read(len4, 4, &read)) || read < 4) return E_FAIL;
        UINT32 layerMaskLen = ReadBE32(len4);
        if (layerMaskLen > 0) {
            LARGE_INTEGER skip{};
            skip.QuadPart = layerMaskLen;
            if (FAILED(stream->Seek(skip, STREAM_SEEK_CUR, nullptr))) return E_FAIL;
        }
    }

    // Read Compression: 0 = Raw, 1 = RLE (PackBits)
    BYTE compBuf[2];
    if (FAILED(stream->Read(compBuf, 2, &read)) || read < 2) return E_FAIL;
    UINT16 compression = ReadBE16(compBuf);

    if (compression != 0 && compression != 1) {
        return E_FAIL;
    }

    if (reqWidth == 0 || reqHeight == 0) {
        reqWidth = 256;
        reqHeight = 256;
    }
    float scale = (std::min)((float)reqWidth / width, (float)reqHeight / height);
    if (scale > 1.0f) scale = 1.0f;
    UINT outW = (std::max)(1U, (UINT)(width * scale));
    UINT outH = (std::max)(1U, (UINT)(height * scale));

    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = (LONG)outW;
    bi.bmiHeader.biHeight = -(LONG)outH; // top-down
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HDC screen = GetDC(nullptr);
    HBITMAP bmp = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screen);

    if (!bmp || !bits) {
        if (bmp) DeleteObject(bmp);
        return E_FAIL;
    }

    BYTE* outPixels = static_cast<BYTE*>(bits);
    UINT channelsToRead = (std::min<UINT>)(channels, 4);

    size_t bytesPerSample = (depth == 16 ? 2 : 1);
    size_t lineBytes = (size_t)width * bytesPerSample;

    if (compression == 1) {
        // RLE PackBits
        size_t totalLines = (size_t)channels * height;
        std::vector<UINT32> lineLengths(totalLines);

        if (isPsb) {
            std::vector<BYTE> rawLen(totalLines * 4);
            if (FAILED(stream->Read(rawLen.data(), (ULONG)rawLen.size(), &read)) || read != rawLen.size()) {
                DeleteObject(bmp);
                return E_FAIL;
            }
            for (size_t i = 0; i < totalLines; ++i) {
                lineLengths[i] = ReadBE32(rawLen.data() + i * 4);
            }
        } else {
            std::vector<BYTE> rawLen(totalLines * 2);
            if (FAILED(stream->Read(rawLen.data(), (ULONG)rawLen.size(), &read)) || read != rawLen.size()) {
                DeleteObject(bmp);
                return E_FAIL;
            }
            for (size_t i = 0; i < totalLines; ++i) {
                lineLengths[i] = ReadBE16(rawLen.data() + i * 2);
            }
        }

        ULARGE_INTEGER rleDataStartPos{};
        LARGE_INTEGER curZero{};
        if (FAILED(stream->Seek(curZero, STREAM_SEEK_CUR, &rleDataStartPos))) {
            DeleteObject(bmp);
            return E_FAIL;
        }

        std::vector<ULONGLONG> lineOffsets(totalLines);
        ULONGLONG curOffset = rleDataStartPos.QuadPart;
        for (size_t i = 0; i < totalLines; ++i) {
            lineOffsets[i] = curOffset;
            curOffset += lineLengths[i];
        }

        std::vector<BYTE> compressedLine;
        std::vector<BYTE> decodedLine(lineBytes);
        std::vector<std::vector<BYTE>> sampledRows(channelsToRead, std::vector<BYTE>(outW));

        for (UINT dstY = 0; dstY < outH; ++dstY) {
            UINT srcY = (UINT)(((ULONGLONG)dstY * height) / outH);
            if (srcY >= height) srcY = height - 1;

            for (UINT ch = 0; ch < channelsToRead; ++ch) {
                size_t lineIdx = (size_t)ch * height + srcY;
                UINT32 lineLen = lineLengths[lineIdx];

                LARGE_INTEGER linePos{};
                linePos.QuadPart = lineOffsets[lineIdx];
                if (FAILED(stream->Seek(linePos, STREAM_SEEK_SET, nullptr))) continue;

                compressedLine.resize(lineLen);
                if (FAILED(stream->Read(compressedLine.data(), lineLen, &read)) || read != lineLen) continue;

                // Decompress PackBits
                size_t inPos = 0, outPos = 0;
                while (inPos < compressedLine.size() && outPos < lineBytes) {
                    int8_t b = (int8_t)compressedLine[inPos++];
                    if (b >= 0) {
                        size_t count = (size_t)b + 1;
                        while (count-- && inPos < compressedLine.size() && outPos < lineBytes) {
                            decodedLine[outPos++] = compressedLine[inPos++];
                        }
                    } else if (b != -128) {
                        size_t count = (size_t)(-b) + 1;
                        if (inPos < compressedLine.size()) {
                            BYTE val = compressedLine[inPos++];
                            while (count-- && outPos < lineBytes) {
                                decodedLine[outPos++] = val;
                            }
                        }
                    }
                }

                // Sample into sampledRows
                std::vector<BYTE>& sRow = sampledRows[ch];
                for (UINT dstX = 0; dstX < outW; ++dstX) {
                    UINT srcX = (UINT)(((ULONGLONG)dstX * width) / outW);
                    if (srcX >= width) srcX = width - 1;
                    sRow[dstX] = decodedLine[srcX * bytesPerSample];
                }
            }

            // Write 32-bit BGRA destination row
            BYTE* dstRow = outPixels + dstY * outW * 4;
            for (UINT dstX = 0; dstX < outW; ++dstX) {
                BYTE r = 0, g = 0, b = 0, a = 255;
                if (colorMode == 1) { // Grayscale
                    r = g = b = sampledRows[0][dstX];
                } else if (colorMode == 4 && channelsToRead >= 4) { // CMYK
                    BYTE c = sampledRows[0][dstX];
                    BYTE m = sampledRows[1][dstX];
                    BYTE y = sampledRows[2][dstX];
                    BYTE k = sampledRows[3][dstX];
                    r = (BYTE)((255 - c) * (255 - k) / 255);
                    g = (BYTE)((255 - m) * (255 - k) / 255);
                    b = (BYTE)((255 - y) * (255 - k) / 255);
                } else { // RGB
                    r = sampledRows[0][dstX];
                    g = (channelsToRead > 1) ? sampledRows[1][dstX] : r;
                    b = (channelsToRead > 2) ? sampledRows[2][dstX] : r;
                    if (channelsToRead > 3) a = sampledRows[3][dstX];
                }

                dstRow[dstX * 4 + 0] = b;
                dstRow[dstX * 4 + 1] = g;
                dstRow[dstX * 4 + 2] = r;
                dstRow[dstX * 4 + 3] = a;
            }
        }
    } else {
        // Raw bytes
        ULARGE_INTEGER rawDataStartPos{};
        LARGE_INTEGER curZero{};
        if (FAILED(stream->Seek(curZero, STREAM_SEEK_CUR, &rawDataStartPos))) {
            DeleteObject(bmp);
            return E_FAIL;
        }

        std::vector<BYTE> rawLine(lineBytes);
        std::vector<std::vector<BYTE>> sampledRows(channelsToRead, std::vector<BYTE>(outW));

        for (UINT dstY = 0; dstY < outH; ++dstY) {
            UINT srcY = (UINT)(((ULONGLONG)dstY * height) / outH);
            if (srcY >= height) srcY = height - 1;

            for (UINT ch = 0; ch < channelsToRead; ++ch) {
                LARGE_INTEGER linePos{};
                linePos.QuadPart = rawDataStartPos.QuadPart + ((size_t)ch * height + srcY) * lineBytes;
                if (FAILED(stream->Seek(linePos, STREAM_SEEK_SET, nullptr))) continue;
                if (FAILED(stream->Read(rawLine.data(), (ULONG)lineBytes, &read)) || read != lineBytes) continue;

                std::vector<BYTE>& sRow = sampledRows[ch];
                for (UINT dstX = 0; dstX < outW; ++dstX) {
                    UINT srcX = (UINT)(((ULONGLONG)dstX * width) / outW);
                    if (srcX >= width) srcX = width - 1;
                    sRow[dstX] = rawLine[srcX * bytesPerSample];
                }
            }

            BYTE* dstRow = outPixels + dstY * outW * 4;
            for (UINT dstX = 0; dstX < outW; ++dstX) {
                BYTE r = 0, g = 0, b = 0, a = 255;
                if (colorMode == 1) {
                    r = g = b = sampledRows[0][dstX];
                } else if (colorMode == 4 && channelsToRead >= 4) {
                    BYTE c = sampledRows[0][dstX];
                    BYTE m = sampledRows[1][dstX];
                    BYTE y = sampledRows[2][dstX];
                    BYTE k = sampledRows[3][dstX];
                    r = (BYTE)((255 - c) * (255 - k) / 255);
                    g = (BYTE)((255 - m) * (255 - k) / 255);
                    b = (BYTE)((255 - y) * (255 - k) / 255);
                } else {
                    r = sampledRows[0][dstX];
                    g = (channelsToRead > 1) ? sampledRows[1][dstX] : r;
                    b = (channelsToRead > 2) ? sampledRows[2][dstX] : r;
                    if (channelsToRead > 3) a = sampledRows[3][dstX];
                }

                dstRow[dstX * 4 + 0] = b;
                dstRow[dstX * 4 + 1] = g;
                dstRow[dstX * 4 + 2] = r;
                dstRow[dstX * 4 + 3] = a;
            }
        }
    }

    *outBitmap = bmp;
    return S_OK;
}

} // namespace

// ─────────────────────────────────────────────────────────────────────────────
// Public Rendering APIs
// ─────────────────────────────────────────────────────────────────────────────

HRESULT RenderPsdStreamToBitmap(IStream* stream, UINT reqWidth, UINT reqHeight, HBITMAP* outBitmap) {
    if (!stream || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;

    try {
        std::vector<BYTE> jpegBytes;
        HRESULT hr = ExtractPsdJpegThumbnail(stream, jpegBytes);

        if (SUCCEEDED(hr) && jpegBytes.size() >= 4) {
            // Decode JPEG using WIC
            ComPtr<IWICImagingFactory> factory;
            hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
            if (SUCCEEDED(hr)) {
                ComPtr<IWICStream> wicStream;
                hr = factory->CreateStream(&wicStream);
                if (SUCCEEDED(hr)) {
                    hr = wicStream->InitializeFromMemory(jpegBytes.data(), (DWORD)jpegBytes.size());
                    if (SUCCEEDED(hr)) {
                        ComPtr<IWICBitmapDecoder> decoder;
                        hr = factory->CreateDecoderFromStream(wicStream.Get(), nullptr, WICDecodeMetadataCacheOnDemand,
                                                              &decoder);
                        if (SUCCEEDED(hr)) {
                            ComPtr<IWICBitmapFrameDecode> frame;
                            hr = decoder->GetFrame(0, &frame);
                            if (SUCCEEDED(hr)) {
                                UINT origW = 0, origH = 0;
                                frame->GetSize(&origW, &origH);

                                if (origW > 0 && origH > 0) {
                                    ComPtr<IWICBitmapSource> source = frame;

                                    // Downscale if requested and larger than target to save RAM
                                    if (reqWidth > 0 && reqHeight > 0 && (origW > reqWidth || origH > reqHeight)) {
                                        float scale = (std::min)((float)reqWidth / origW, (float)reqHeight / origH);
                                        UINT targetW = (std::max)(1U, (UINT)(origW * scale));
                                        UINT targetH = (std::max)(1U, (UINT)(origH * scale));

                                        ComPtr<IWICBitmapScaler> scaler;
                                        if (SUCCEEDED(factory->CreateBitmapScaler(&scaler))) {
                                            if (SUCCEEDED(scaler->Initialize(source.Get(), targetW, targetH,
                                                                             WICBitmapInterpolationModeFant))) {
                                                source = scaler;
                                            }
                                        }
                                    }

                                    ComPtr<IWICFormatConverter> converter;
                                    hr = factory->CreateFormatConverter(&converter);
                                    if (SUCCEEDED(hr)) {
                                        hr = converter->Initialize(source.Get(), GUID_WICPixelFormat32bppBGRA,
                                                                   WICBitmapDitherTypeNone, nullptr, 0.0,
                                                                   WICBitmapPaletteTypeCustom);
                                        if (SUCCEEDED(hr)) {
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
                                            HDC screen = GetDC(nullptr);
                                            HBITMAP bmp =
                                                CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
                                            ReleaseDC(nullptr, screen);

                                            if (bmp && bits) {
                                                hr = converter->CopyPixels(nullptr, finalW * 4, finalW * finalH * 4,
                                                                           static_cast<BYTE*>(bits));
                                                if (SUCCEEDED(hr)) {
                                                    *outBitmap = bmp;
                                                    return S_OK;
                                                }
                                                DeleteObject(bmp);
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

        // Fallback: decode PSD composite image
        LARGE_INTEGER zero{};
        stream->Seek(zero, STREAM_SEEK_SET, nullptr);
        return DecodePsdCompositeToBitmap(stream, reqWidth, reqHeight, outBitmap);
    } catch (...) {
        return E_FAIL;
    }
}

HRESULT RenderPsdToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!filePath || !outBitmap) return E_INVALIDARG;
    IStream* stream = nullptr;
    HRESULT hr = SHCreateStreamOnFileEx(filePath, STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL, FALSE,
                                        nullptr, &stream);
    if (FAILED(hr)) return hr;
    hr = RenderPsdStreamToBitmap(stream, width, height, outBitmap);
    stream->Release();
    return hr;
}

HRESULT RenderPsdStreamToWindow(IStream* stream, HWND hwnd) {
    if (!stream || !IsWindow(hwnd)) return E_INVALIDARG;
    RECT rc{};
    GetClientRect(hwnd, &rc);
    UINT width = (UINT)(std::max)(1L, rc.right - rc.left);
    UINT height = (UINT)(std::max)(1L, rc.bottom - rc.top);

    HBITMAP bitmap = nullptr;
    HRESULT hr = RenderPsdStreamToBitmap(stream, width, height, &bitmap);
    if (FAILED(hr)) return hr;

    HDC windowDc = GetDC(hwnd);
    HDC memoryDc = CreateCompatibleDC(windowDc);
    HGDIOBJ old = SelectObject(memoryDc, bitmap);

    BITMAP bm{};
    GetObjectW(bitmap, sizeof(bm), &bm);

    HBRUSH bgBrush = CreateSolidBrush(RGB(32, 32, 32));
    FillRect(windowDc, &rc, bgBrush);
    DeleteObject(bgBrush);

    if (bm.bmWidth > 0 && bm.bmHeight > 0) {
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
    }

    SelectObject(memoryDc, old);
    DeleteDC(memoryDc);
    ReleaseDC(hwnd, windowDc);
    DeleteObject(bitmap);
    return S_OK;
}

HRESULT RenderPsdToWindow(const wchar_t* filePath, HWND hwnd) {
    if (!filePath || !IsWindow(hwnd)) return E_INVALIDARG;
    IStream* stream = nullptr;
    HRESULT hr = SHCreateStreamOnFileEx(filePath, STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL, FALSE,
                                        nullptr, &stream);
    if (FAILED(hr)) return hr;
    hr = RenderPsdStreamToWindow(stream, hwnd);
    stream->Release();
    return hr;
}
