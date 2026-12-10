// SPDX-License-Identifier: MIT
// IptRender.cpp: ShellThumbs thumbnail and preview renderer for ipt formats.
#include "IptRender.h"
#include "../../common/ZipExtractor.h"

namespace {

bool ExtractIptThumbnail(const uint8_t* data, size_t size, std::vector<uint8_t>& outImage) {
    if (!data || size < 16) return false;

    // 1. Search for PNG signature: \x89PNG\r\n\x1a\n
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

                // Check that tag is 4 ASCII letters
                bool validTag = true;
                for (int i = 0; i < 4; ++i) {
                    if (!((tag[i] >= 'A' && tag[i] <= 'Z') || (tag[i] >= 'a' && tag[i] <= 'z'))) {
                        validTag = false;
                        break;
                    }
                }
                if (!validTag) break;

                if (memcmp(tag, "IDAT", 4) == 0) {
                    hasIdat = true;
                }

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
                // Autodesk Inventor stream omitted IEND footer. Append synthetic IEND chunk.
                outImage.assign(&data[pngStart], &data[chunkPos]);
                static const uint8_t syntheticIend[12] = {
                    0x00, 0x00, 0x00, 0x00, // length = 0
                    'I',  'E',  'N',  'D',  // chunk tag
                    0xAE, 0x42, 0x60, 0x82  // CRC32 of "IEND"
                };
                outImage.insert(outImage.end(), syntheticIend, syntheticIend + 12);
                return true;
            }
        }
        ++pos;
    }

    // 2. Search for JPEG SOI marker (\xFF\xD8\xFF)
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

HRESULT RenderIptStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!stream || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;
    std::vector<uint8_t> buf;
    if (!ShellThumbs::ReadSourceBytes(nullptr, stream, buf)) return E_FAIL;
    std::vector<uint8_t> imgBytes;
    if (!ExtractIptThumbnail(buf.data(), buf.size(), imgBytes)) return E_FAIL;
    return ShellThumbs::DecodeWicImage(imgBytes.data(), imgBytes.size(), width, height, outBitmap);
}

HRESULT RenderIptToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!filePath || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;
    std::vector<uint8_t> buf;
    if (!ShellThumbs::ReadSourceBytes(filePath, nullptr, buf)) return E_FAIL;
    std::vector<uint8_t> imgBytes;
    if (!ExtractIptThumbnail(buf.data(), buf.size(), imgBytes)) return E_FAIL;
    return ShellThumbs::DecodeWicImage(imgBytes.data(), imgBytes.size(), width, height, outBitmap);
}

HRESULT RenderIptStreamToWindow(IStream* stream, HWND hwnd) {
    if (!stream || !IsWindow(hwnd)) return E_INVALIDARG;
    RECT rc{};
    GetClientRect(hwnd, &rc);
    int width = rc.right - rc.left;
    int height = rc.bottom - rc.top;
    if (width <= 0 || height <= 0) return S_OK;

    HBITMAP bitmap = nullptr;
    HRESULT hr = RenderIptStreamToBitmap(stream, (UINT)width, (UINT)height, &bitmap);
    if (FAILED(hr) || !bitmap) return hr;

    hr = ShellThumbs::RenderBitmapToWindow(bitmap, hwnd);
    DeleteObject(bitmap);
    return hr;
}

HRESULT RenderIptToWindow(const wchar_t* filePath, HWND hwnd) {
    if (!filePath || !IsWindow(hwnd)) return E_INVALIDARG;
    Microsoft::WRL::ComPtr<IStream> stream;
    HRESULT hr = SHCreateStreamOnFileEx(filePath, STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL, FALSE,
                                        nullptr, &stream);
    if (FAILED(hr)) return hr;
    return RenderIptStreamToWindow(stream.Get(), hwnd);
}
