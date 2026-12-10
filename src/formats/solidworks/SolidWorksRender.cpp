// SPDX-License-Identifier: MIT
// SolidWorksRender.cpp: ShellThumbs thumbnail and preview renderer for solidworks formats.
#include "SolidWorksRender.h"
#include "../../common/ZipExtractor.h"
#include <cstring>
#include <algorithm>
#include <vector>
#include <string>

namespace ShellThumbs {

namespace {

inline uint8_t RolByte(uint8_t b, int shift) {
    shift &= 7;
    if (shift == 0) return b;
    return (uint8_t)((b << shift) | (b >> (8 - shift)));
}

bool ExtractSolidWorksThumbnail(const uint8_t* data, size_t size, std::vector<uint8_t>& outImage) {
    if (!data || size < 64) return false;

    // 1. Modern SolidWorks 2015+ container parser
    // Check if byte 7 holds a valid ROL key (usually 4)
    uint8_t key = data[7];
    static const uint8_t kMarker[6] = {0x14, 0x00, 0x06, 0x00, 0x08, 0x00};

    size_t pos = 0;
    while (pos + 26 <= size) {
        // Fast scan for marker prefix 0x14, 0x00, 0x06, 0x00, 0x08, 0x00
        const uint8_t* hit = (const uint8_t*)memchr(&data[pos], 0x14, size - pos - 25);
        if (!hit) break;
        size_t idx = hit - data;
        pos = idx + 1;

        if (memcmp(&data[idx], kMarker, 6) != 0) continue;

        uint32_t csz = *(const uint32_t*)&data[idx + 14];
        uint32_t usz = *(const uint32_t*)&data[idx + 18];
        uint32_t nsz = *(const uint32_t*)&data[idx + 22];

        if (nsz == 0 || nsz > 512 || idx + 26 + nsz + csz > size) continue;

        // Decode stream name
        std::string name;
        name.resize(nsz);
        for (uint32_t i = 0; i < nsz; ++i) {
            name[i] = (char)RolByte(data[idx + 26 + i], key);
        }

        if (name.find("PreviewPNG") != std::string::npos || name.find("Preview") != std::string::npos) {
            if (usz > 0 && usz <= 16 * 1024 * 1024 && csz > 0) {
                std::vector<uint8_t> decomp(usz);
                unsigned long destLen = (unsigned long)usz;
                unsigned long srcLen = (unsigned long)csz;
                const uint8_t* payload = &data[idx + 26 + nsz];

                int r = puff(decomp.data(), &destLen, payload, &srcLen);
                if (r == 0 && destLen == usz) {
                    // Check if decompressed is a valid PNG
                    if (destLen >= 8 && memcmp(decomp.data(), "\x89PNG\r\n\x1a\n", 8) == 0) {
                        outImage = std::move(decomp);
                        return true;
                    }
                    // Or standard BMP header / DIB
                    if (destLen >= 40 && *(const uint32_t*)&decomp[4] == 40) {
                        // BITMAPINFOHEADER at offset 4
                        uint32_t dibSize = destLen - 4;
                        outImage.resize(14 + dibSize);
                        outImage[0] = 'B';
                        outImage[1] = 'M';
                        *(uint32_t*)&outImage[2] = 14 + dibSize;
                        *(uint32_t*)&outImage[6] = 0;
                        *(uint32_t*)&outImage[10] = 14 + 40;
                        memcpy(&outImage[14], &decomp[4], dibSize);
                        return true;
                    }
                }
            }
        }
    }

    // 2. Direct embedded PNG stream scanner
    pos = 0;
    static const uint8_t pngSig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    while (pos + 8 <= size) {
        if (memcmp(&data[pos], pngSig, 8) == 0) {
            size_t pngStart = pos;
            size_t chunkPos = pos + 8;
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
            }
        }
        ++pos;
    }

    // 3. Direct embedded JPEG scanner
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
            pos = eod;
        } else {
            ++pos;
        }
    }

    return false;
}

} // namespace

HRESULT RenderSolidWorksStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!stream || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;
    std::vector<uint8_t> buf;
    if (!ShellThumbs::ReadSourceBytes(nullptr, stream, buf)) return E_FAIL;
    std::vector<uint8_t> imgBytes;
    if (!ExtractSolidWorksThumbnail(buf.data(), buf.size(), imgBytes)) return E_FAIL;
    return ShellThumbs::DecodeWicImage(imgBytes.data(), imgBytes.size(), width, height, outBitmap);
}

HRESULT RenderSolidWorksToBitmap(LPCWSTR filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!filePath || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;
    std::vector<uint8_t> buf;
    if (!ShellThumbs::ReadSourceBytes(filePath, nullptr, buf)) return E_FAIL;
    std::vector<uint8_t> imgBytes;
    if (!ExtractSolidWorksThumbnail(buf.data(), buf.size(), imgBytes)) return E_FAIL;
    return ShellThumbs::DecodeWicImage(imgBytes.data(), imgBytes.size(), width, height, outBitmap);
}

HRESULT RenderSolidWorksStreamToWindow(IStream* stream, HWND hwnd) {
    if (!stream || !IsWindow(hwnd)) return E_INVALIDARG;
    std::vector<uint8_t> buf;
    if (!ShellThumbs::ReadSourceBytes(nullptr, stream, buf)) return E_FAIL;
    std::vector<uint8_t> imgBytes;
    if (!ExtractSolidWorksThumbnail(buf.data(), buf.size(), imgBytes)) return E_FAIL;

    RECT rc{};
    GetClientRect(hwnd, &rc);
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return S_OK;

    HBITMAP bmp = nullptr;
    HRESULT hr = ShellThumbs::DecodeWicImage(imgBytes.data(), imgBytes.size(), (UINT)w, (UINT)h, &bmp);
    if (FAILED(hr) || !bmp) return hr;

    hr = ShellThumbs::RenderBitmapToWindow(bmp, hwnd);
    DeleteObject(bmp);
    return hr;
}

HRESULT RenderSolidWorksToWindow(LPCWSTR filePath, HWND hwnd) {
    if (!filePath || !IsWindow(hwnd)) return E_INVALIDARG;
    std::vector<uint8_t> buf;
    if (!ShellThumbs::ReadSourceBytes(filePath, nullptr, buf)) return E_FAIL;
    std::vector<uint8_t> imgBytes;
    if (!ExtractSolidWorksThumbnail(buf.data(), buf.size(), imgBytes)) return E_FAIL;

    RECT rc{};
    GetClientRect(hwnd, &rc);
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return S_OK;

    HBITMAP bmp = nullptr;
    HRESULT hr = ShellThumbs::DecodeWicImage(imgBytes.data(), imgBytes.size(), (UINT)w, (UINT)h, &bmp);
    if (FAILED(hr) || !bmp) return hr;

    hr = ShellThumbs::RenderBitmapToWindow(bmp, hwnd);
    DeleteObject(bmp);
    return hr;
}

} // namespace ShellThumbs
