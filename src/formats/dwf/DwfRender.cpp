// SPDX-License-Identifier: MIT
// DwfRender.cpp: ShellThumbs thumbnail and preview renderer for dwf formats.
#include "DwfRender.h"
#include "../../common/ZipExtractor.h"
#include <vector>
#include <string>
#include <algorithm>

namespace {

bool ExtractDwfThumbnail(const uint8_t* p, size_t size, std::vector<uint8_t>& outImage) {
    if (!p || size < 16) return false;

    // 1. DWF (ZIP package) entry inspection
    std::vector<ShellThumbs::ZipEntry> entries;
    if (ShellThumbs::ReadZipCentralDirectory(p, size, entries)) {
        const ShellThumbs::ZipEntry* bestEntry = nullptr;
        int bestScore = -1;

        for (const auto& entry : entries) {
            std::string nameLower = entry.name;
            std::transform(nameLower.begin(), nameLower.end(), nameLower.begin(),
                           [](unsigned char c) { return (char)::tolower(c); });

            bool isBmp = (nameLower.length() >= 4 && nameLower.rfind(".bmp") == nameLower.length() - 4);
            bool isJpg = (nameLower.length() >= 4 && nameLower.rfind(".jpg") == nameLower.length() - 4) ||
                         (nameLower.length() >= 5 && nameLower.rfind(".jpeg") == nameLower.length() - 5);
            bool isPng = (nameLower.length() >= 4 && nameLower.rfind(".png") == nameLower.length() - 4);

            if (isBmp || isJpg || isPng) {
                int score = 0;
                if (nameLower.find("thumbnail") != std::string::npos) score += 100;
                if (nameLower.find("preview") != std::string::npos) score += 90;
                if (nameLower.find("icon") != std::string::npos) score += 50;
                if (nameLower.find("section") != std::string::npos || nameLower.find("emodel") != std::string::npos)
                    score += 40;
                if (isBmp) score += 20;
                if (isPng) score += 15;
                if (isJpg) score += 10;

                if (score > bestScore) {
                    bestScore = score;
                    bestEntry = &entry;
                }
            }
        }

        if (bestEntry) {
            if (ShellThumbs::ExtractZipFileData(p, size, *bestEntry, outImage)) {
                return true;
            }
        }
    }

    // 2. Fallback: Raw scan for embedded BMP
    size_t pos = 0;
    while (pos + 54 <= size) {
        if (p[pos] == 'B' && p[pos + 1] == 'M') {
            uint32_t bmpSz = *(const uint32_t*)&p[pos + 2];
            uint32_t biSz = *(const uint32_t*)&p[pos + 14];
            int32_t w = *(const int32_t*)&p[pos + 18];
            int32_t h = *(const int32_t*)&p[pos + 22];
            if (biSz == 40 && w > 0 && h != 0 && bmpSz > 54 && pos + bmpSz <= size) {
                outImage.assign(&p[pos], &p[pos + bmpSz]);
                return true;
            }
        }
        ++pos;
    }

    // 3. Fallback: Raw scan for embedded JPEG
    pos = 0;
    while (pos + 4 <= size) {
        if (p[pos] == 0xFF && p[pos + 1] == 0xD8 && p[pos + 2] == 0xFF) {
            size_t jpgStart = pos;
            size_t eod = pos + 2;
            while (eod + 1 < size) {
                if (p[eod] == 0xFF && p[eod + 1] == 0xD9) {
                    if (eod + 2 - jpgStart > 512) {
                        outImage.assign(&p[jpgStart], &p[eod + 2]);
                        return true;
                    }
                    break;
                }
                ++eod;
            }
        }
        ++pos;
    }

    // 4. Fallback: Raw scan for embedded PNG
    pos = 0;
    static const uint8_t pngSig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    while (pos + 8 <= size) {
        if (memcmp(&p[pos], pngSig, 8) == 0) {
            size_t pngStart = pos;
            size_t chunkPos = pos + 8;
            while (chunkPos + 8 <= size) {
                uint32_t chunkLen = ((uint32_t)p[chunkPos] << 24) | ((uint32_t)p[chunkPos + 1] << 16) |
                                    ((uint32_t)p[chunkPos + 2] << 8) | (uint32_t)p[chunkPos + 3];
                const uint8_t* tag = &p[chunkPos + 4];
                if (chunkPos + 12 + chunkLen > size) break;
                chunkPos += 12 + chunkLen;
                if (memcmp(tag, "IEND", 4) == 0) {
                    outImage.assign(&p[pngStart], &p[chunkPos]);
                    return true;
                }
            }
        }
        ++pos;
    }

    return false;
}

} // namespace

HRESULT RenderDwfStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!stream || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;
    std::vector<uint8_t> buf;
    if (!ShellThumbs::ReadSourceBytes(nullptr, stream, buf)) return E_FAIL;
    std::vector<uint8_t> imgBytes;
    if (!ExtractDwfThumbnail(buf.data(), buf.size(), imgBytes)) return E_FAIL;
    return ShellThumbs::DecodeWicImage(imgBytes.data(), imgBytes.size(), width, height, outBitmap);
}

HRESULT RenderDwfToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!filePath || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;
    std::vector<uint8_t> buf;
    if (!ShellThumbs::ReadSourceBytes(filePath, nullptr, buf)) return E_FAIL;
    std::vector<uint8_t> imgBytes;
    if (!ExtractDwfThumbnail(buf.data(), buf.size(), imgBytes)) return E_FAIL;
    return ShellThumbs::DecodeWicImage(imgBytes.data(), imgBytes.size(), width, height, outBitmap);
}

HRESULT RenderDwfStreamToWindow(IStream* stream, HWND hwnd) {
    if (!stream || !IsWindow(hwnd)) return E_INVALIDARG;
    HBITMAP bmp = nullptr;
    HRESULT hr = RenderDwfStreamToBitmap(stream, 0, 0, &bmp);
    if (FAILED(hr)) return hr;
    hr = ShellThumbs::RenderBitmapToWindow(bmp, hwnd);
    DeleteObject(bmp);
    return hr;
}

HRESULT RenderDwfToWindow(const wchar_t* filePath, HWND hwnd) {
    if (!filePath || !IsWindow(hwnd)) return E_INVALIDARG;
    HBITMAP bmp = nullptr;
    HRESULT hr = RenderDwfToBitmap(filePath, 0, 0, &bmp);
    if (FAILED(hr)) return hr;
    hr = ShellThumbs::RenderBitmapToWindow(bmp, hwnd);
    DeleteObject(bmp);
    return hr;
}
