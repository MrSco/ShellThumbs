// SPDX-License-Identifier: MIT
// RfaRender.cpp: ShellThumbs thumbnail and preview renderer for rfa formats.
#include "RfaRender.h"
#include "../../common/ZipExtractor.h"
#include <vector>
#include <algorithm>

namespace {

bool ExtractRfaThumbnail(const uint8_t* data, size_t size, std::vector<uint8_t>& outImage) {
    if (!data || size < 16) return false;

    // 1. Scan for embedded PNG signature: \x89PNG\r\n\x1a\n
    static const uint8_t pngSig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    size_t pos = 0;
    while (pos + 8 <= size) {
        if (memcmp(&data[pos], pngSig, 8) == 0) {
            size_t pngStart = pos;
            size_t chunkPos = pos + 8;
            bool hasIdat = false;
            bool completed = false;

            while (chunkPos + 8 <= size) {
                uint32_t chunkLen = ((uint32_t)data[chunkPos] << 24) | ((uint32_t)data[chunkPos + 1] << 16) |
                                    ((uint32_t)data[chunkPos + 2] << 8) | (uint32_t)data[chunkPos + 3];
                const uint8_t* tag = &data[chunkPos + 4];

                bool validTag = true;
                for (int i = 0; i < 4; ++i) {
                    if (!((tag[i] >= 'A' && tag[i] <= 'Z') || (tag[i] >= 'a' && tag[i] <= 'z'))) {
                        validTag = false;
                        break;
                    }
                }
                if (!validTag) break;

                if (memcmp(tag, "IDAT", 4) == 0) hasIdat = true;

                if (chunkPos + 12 + chunkLen > size) break;
                chunkPos += 12 + chunkLen;

                if (memcmp(tag, "IEND", 4) == 0) {
                    outImage.assign(&data[pngStart], &data[chunkPos]);
                    completed = true;
                    break;
                }
            }

            if (completed) {
                return true;
            } else if (hasIdat) {
                outImage.assign(&data[pngStart], &data[chunkPos]);
                static const uint8_t syntheticIend[12] = {0x00, 0x00, 0x00, 0x00, 'I',  'E',
                                                          'N',  'D',  0xAE, 0x42, 0x60, 0x82};
                outImage.insert(outImage.end(), syntheticIend, syntheticIend + 12);
                return true;
            }
        }
        ++pos;
    }

    // 2. Scan for JPEG SOI marker (\xFF\xD8\xFF)
    pos = 0;
    while (pos + 4 <= size) {
        if (data[pos] == 0xFF && data[pos + 1] == 0xD8 && data[pos + 2] == 0xFF) {
            size_t jpgStart = pos;
            size_t eod = pos + 2;
            while (eod + 1 < size) {
                if (data[eod] == 0xFF && data[eod + 1] == 0xD9) {
                    if (eod + 2 - jpgStart > 512) {
                        outImage.assign(&data[jpgStart], &data[eod + 2]);
                        return true;
                    }
                    break;
                }
                ++eod;
            }
        }
        ++pos;
    }

    // 3. Scan for embedded BMP (BM header)
    pos = 0;
    while (pos + 54 <= size) {
        if (data[pos] == 'B' && data[pos + 1] == 'M') {
            uint32_t bmpSz = *(const uint32_t*)&data[pos + 2];
            uint32_t biSz = *(const uint32_t*)&data[pos + 14];
            if (biSz == 40 && bmpSz > 54 && pos + bmpSz <= size) {
                outImage.assign(&data[pos], &data[pos + bmpSz]);
                return true;
            }
        }
        ++pos;
    }

    return false;
}

} // namespace

HRESULT RenderRfaStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!stream || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;
    std::vector<uint8_t> buf;
    if (!ShellThumbs::ReadSourceBytes(nullptr, stream, buf)) return E_FAIL;
    std::vector<uint8_t> imgBytes;
    if (!ExtractRfaThumbnail(buf.data(), buf.size(), imgBytes)) return E_FAIL;
    return ShellThumbs::DecodeWicImage(imgBytes.data(), imgBytes.size(), width, height, outBitmap);
}

HRESULT RenderRfaToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!filePath || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;
    std::vector<uint8_t> buf;
    if (!ShellThumbs::ReadSourceBytes(filePath, nullptr, buf)) return E_FAIL;
    std::vector<uint8_t> imgBytes;
    if (!ExtractRfaThumbnail(buf.data(), buf.size(), imgBytes)) return E_FAIL;
    return ShellThumbs::DecodeWicImage(imgBytes.data(), imgBytes.size(), width, height, outBitmap);
}

HRESULT RenderRfaStreamToWindow(IStream* stream, HWND hwnd) {
    if (!stream || !IsWindow(hwnd)) return E_INVALIDARG;
    HBITMAP bmp = nullptr;
    HRESULT hr = RenderRfaStreamToBitmap(stream, 0, 0, &bmp);
    if (FAILED(hr)) return hr;
    hr = ShellThumbs::RenderBitmapToWindow(bmp, hwnd);
    DeleteObject(bmp);
    return hr;
}

HRESULT RenderRfaToWindow(const wchar_t* filePath, HWND hwnd) {
    if (!filePath || !IsWindow(hwnd)) return E_INVALIDARG;
    HBITMAP bmp = nullptr;
    HRESULT hr = RenderRfaToBitmap(filePath, 0, 0, &bmp);
    if (FAILED(hr)) return hr;
    hr = ShellThumbs::RenderBitmapToWindow(bmp, hwnd);
    DeleteObject(bmp);
    return hr;
}
