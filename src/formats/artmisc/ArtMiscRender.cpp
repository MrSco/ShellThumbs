// SPDX-License-Identifier: MIT
// ArtMiscRender.cpp: ShellThumbs thumbnail and preview renderer for artmisc formats.
#include "ArtMiscRender.h"
#include "../../common/ZipExtractor.h"
#include <wincrypt.h>
#include <vector>
#include <string>
#include <algorithm>

#pragma comment(lib, "crypt32.lib")

namespace ShellThumbs {

namespace {

// Helper: Decode base64 using Win32 CryptStringToBinaryW
bool DecodeBase64(const wchar_t* b64Str, DWORD len, std::vector<uint8_t>& outBytes) {
    if (!b64Str || len == 0) return false;
    DWORD binarySize = 0;
    if (!CryptStringToBinaryW(b64Str, len, CRYPT_STRING_BASE64, nullptr, &binarySize, nullptr, nullptr)) {
        return false;
    }
    outBytes.resize(binarySize);
    return CryptStringToBinaryW(b64Str, len, CRYPT_STRING_BASE64, outBytes.data(), &binarySize, nullptr, nullptr) !=
           FALSE;
}

bool DecodeBase64A(const char* b64Str, DWORD len, std::vector<uint8_t>& outBytes) {
    if (!b64Str || len == 0) return false;
    DWORD binarySize = 0;
    if (!CryptStringToBinaryA(b64Str, len, CRYPT_STRING_BASE64, nullptr, &binarySize, nullptr, nullptr)) {
        return false;
    }
    outBytes.resize(binarySize);
    return CryptStringToBinaryA(b64Str, len, CRYPT_STRING_BASE64, outBytes.data(), &binarySize, nullptr, nullptr) !=
           FALSE;
}

// 1. LightBurn (.lbrn, .lbrn2)
// XML format with <Thumbnail>base64-png-data</Thumbnail> or <Thumbnail Value="base64-png-data"/>
bool ExtractLightBurnImage(const uint8_t* data, size_t size, std::vector<uint8_t>& outImage) {
    if (!data || size < 32) return false;
    std::string text((const char*)data, (std::min)(size, (size_t)(16 * 1024 * 1024)));

    // Try <Thumbnail ...>...</Thumbnail>
    size_t tagStart = text.find("<Thumbnail");
    if (tagStart != std::string::npos) {
        size_t tagClose = text.find('>', tagStart);
        if (tagClose != std::string::npos) {
            size_t tagEnd = text.find("</Thumbnail>", tagClose);
            if (tagEnd != std::string::npos && tagEnd > tagClose + 1) {
                const char* b64 = &text[tagClose + 1];
                DWORD b64Len = (DWORD)(tagEnd - (tagClose + 1));
                if (DecodeBase64A(b64, b64Len, outImage)) return true;
            }
            // Check for Value="..." or Source="..." or data="..." attribute
            for (const char* attr : {"Value=\"", "Source=\"", "data=\""}) {
                size_t valPos = text.find(attr, tagStart);
                if (valPos != std::string::npos && valPos < tagClose) {
                    valPos += strlen(attr);
                    size_t quoteEnd = text.find('\"', valPos);
                    if (quoteEnd != std::string::npos && quoteEnd > valPos) {
                        if (DecodeBase64A(&text[valPos], (DWORD)(quoteEnd - valPos), outImage)) return true;
                    }
                }
            }
        }
    }
    // Fallback: If no embedded thumbnail in .lbrn, check if it has vector shapes to render
    // Let's check for vx="..." vy="..."
    if (text.find("vx=\"") != std::string::npos && text.find("vy=\"") != std::string::npos) {
        // Collect coordinate pairs
        std::vector<std::pair<float, float>> pts;
        size_t pos = 0;
        while ((pos = text.find("vx=\"", pos)) != std::string::npos) {
            pos += 4;
            size_t q1 = text.find('\"', pos);
            if (q1 == std::string::npos) break;
            std::string vxStr = text.substr(pos, q1 - pos);
            size_t vyPos = text.find("vy=\"", q1);
            if (vyPos == std::string::npos || vyPos > q1 + 40) continue;
            vyPos += 4;
            size_t q2 = text.find('\"', vyPos);
            if (q2 == std::string::npos) break;
            std::string vyStr = text.substr(vyPos, q2 - vyPos);
            try {
                float vx = std::stof(vxStr);
                float vy = std::stof(vyStr);
                pts.push_back({vx, vy});
            } catch (...) {
            }
            pos = q2 + 1;
            if (pts.size() >= 10000) break;
        }

        if (pts.size() >= 2) {
            float minX = pts[0].first, maxX = pts[0].first;
            float minY = pts[0].second, maxY = pts[0].second;
            for (const auto& p : pts) {
                if (p.first < minX) minX = p.first;
                if (p.first > maxX) maxX = p.first;
                if (p.second < minY) minY = p.second;
                if (p.second > maxY) maxY = p.second;
            }
            float w = maxX - minX;
            float h = maxY - minY;
            if (w > 0.0001f && h > 0.0001f) {
                const int bmpW = 512, bmpH = 512;
                float scale = 440.0f / (std::max)(w, h);
                std::vector<uint8_t> pixels(bmpW * bmpH * 3, 30); // dark background
                for (const auto& p : pts) {
                    int px = (int)(36.0f + (p.first - minX) * scale);
                    int py = (int)(36.0f + (p.second - minY) * scale);
                    if (px >= 1 && px < bmpW - 1 && py >= 1 && py < bmpH - 1) {
                        for (int dy = -1; dy <= 1; ++dy) {
                            for (int dx = -1; dx <= 1; ++dx) {
                                int idx = ((py + dy) * bmpW + (px + dx)) * 3;
                                pixels[idx] = 240;     // B
                                pixels[idx + 1] = 130; // G
                                pixels[idx + 2] = 40;  // R
                            }
                        }
                    }
                }
                // Construct standard 24-bit BMP
                uint32_t rowSize = ((bmpW * 3 + 3) / 4) * 4;
                uint32_t imageSize = rowSize * bmpH;
                uint32_t fileSize = 54 + imageSize;
                outImage.resize(fileSize);
                uint8_t* hdr = outImage.data();
                hdr[0] = 'B';
                hdr[1] = 'M';
                *(uint32_t*)&hdr[2] = fileSize;
                *(uint32_t*)&hdr[10] = 54;
                *(uint32_t*)&hdr[14] = 40;
                *(int32_t*)&hdr[18] = bmpW;
                *(int32_t*)&hdr[22] = -bmpH; // top-down
                *(uint16_t*)&hdr[26] = 1;
                *(uint16_t*)&hdr[28] = 24;
                *(uint32_t*)&hdr[34] = imageSize;
                for (int y = 0; y < bmpH; ++y) {
                    memcpy(hdr + 54 + y * rowSize, &pixels[y * bmpW * 3], bmpW * 3);
                }
                return true;
            }
        }
    }
    return false;
}

// 2. Paint.NET (.pdn)
// Header contains "PDN3" followed by XML header containing <thumb ...>base64-png</thumb> or embedded PNG
bool ExtractPdnImage(const uint8_t* data, size_t size, std::vector<uint8_t>& outImage) {
    if (!data || size < 32) return false;
    // Check for "PDN3" magic
    if (size >= 4 && memcmp(data, "PDN3", 4) == 0) {
        // Scan first 1 MB for <thumb png="base64" or <thumb>base64</thumb>
        size_t scanLen = (std::min)(size, (size_t)(1024 * 1024));
        std::string text((const char*)data, scanLen);
        size_t thumbPos = text.find("<thumb");
        if (thumbPos != std::string::npos) {
            size_t valPos = text.find("png=\"", thumbPos);
            if (valPos != std::string::npos) {
                valPos += 5;
                size_t quoteEnd = text.find('\"', valPos);
                if (quoteEnd != std::string::npos && quoteEnd > valPos) {
                    if (DecodeBase64A(&text[valPos], (DWORD)(quoteEnd - valPos), outImage)) return true;
                }
            }
            size_t tagClose = text.find('>', thumbPos);
            if (tagClose != std::string::npos) {
                size_t tagEnd = text.find("</thumb>", tagClose);
                if (tagEnd != std::string::npos && tagEnd > tagClose + 1) {
                    if (DecodeBase64A(&text[tagClose + 1], (DWORD)(tagEnd - tagClose - 1), outImage)) return true;
                }
            }
        }
    }

    // Fallback: Scan for embedded PNG signature
    static const uint8_t pngSig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    for (size_t i = 0; i + 8 <= size; ++i) {
        if (memcmp(&data[i], pngSig, 8) == 0) {
            // Find IEND
            for (size_t j = i + 8; j + 12 <= size; ++j) {
                if (memcmp(&data[j + 4], "IEND", 4) == 0) {
                    outImage.assign(&data[i], &data[j + 12]);
                    return true;
                }
            }
        }
    }
    return false;
}

// 3. Affinity (.afdesign, .afphoto, .afpub)
// Embedded PNG signature scan with IEND validation
bool ExtractAffinityImage(const uint8_t* data, size_t size, std::vector<uint8_t>& outImage) {
    if (!data || size < 64) return false;
    static const uint8_t pngSig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    for (size_t i = 0; i + 8 <= size; ++i) {
        if (memcmp(&data[i], pngSig, 8) == 0) {
            for (size_t j = i + 8; j + 12 <= size; ++j) {
                if (memcmp(&data[j + 4], "IEND", 4) == 0) {
                    size_t len = (j + 12) - i;
                    if (len >= 512) { // Valid non-trivial PNG
                        outImage.assign(&data[i], &data[j + 12]);
                        return true;
                    }
                }
            }
        }
    }
    return false;
}

// 4. Clip Studio Paint (.clip)
// SQLite 3 database format with CanvasPreview PNG blob
bool ExtractClipImage(const uint8_t* data, size_t size, std::vector<uint8_t>& outImage) {
    if (!data || size < 64) return false;
    // Direct scan for PNG signature
    static const uint8_t pngSig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    for (size_t i = 0; i + 8 <= size; ++i) {
        if (memcmp(&data[i], pngSig, 8) == 0) {
            for (size_t j = i + 8; j + 12 <= size; ++j) {
                if (memcmp(&data[j + 4], "IEND", 4) == 0) {
                    size_t len = (j + 12) - i;
                    if (len >= 512) {
                        outImage.assign(&data[i], &data[j + 12]);
                        return true;
                    }
                }
            }
        }
    }
    return false;
}

// Helper: Convert raw RGB565 buffer to 24-bit BMP image
bool ConvertRgb565ToBmp(const uint8_t* raw565, uint32_t width, uint32_t height, std::vector<uint8_t>& outBmp) {
    if (!raw565 || width == 0 || height == 0 || width > 4096 || height > 4096) return false;
    uint32_t rowSize = ((width * 3 + 3) / 4) * 4;
    uint32_t imageSize = rowSize * height;
    uint32_t fileSize = 54 + imageSize;
    outBmp.resize(fileSize);
    uint8_t* hdr = outBmp.data();
    hdr[0] = 'B';
    hdr[1] = 'M';
    *(uint32_t*)&hdr[2] = fileSize;
    *(uint32_t*)&hdr[10] = 54;
    *(uint32_t*)&hdr[14] = 40;
    *(int32_t*)&hdr[18] = (int32_t)width;
    *(int32_t*)&hdr[22] = -(int32_t)height; // top-down
    *(uint16_t*)&hdr[26] = 1;
    *(uint16_t*)&hdr[28] = 24;
    *(uint32_t*)&hdr[34] = imageSize;

    for (uint32_t y = 0; y < height; ++y) {
        uint8_t* dstRow = hdr + 54 + y * rowSize;
        const uint16_t* srcRow = (const uint16_t*)(raw565 + y * width * 2);
        for (uint32_t x = 0; x < width; ++x) {
            uint16_t c = srcRow[x];
            uint8_t r = (uint8_t)(((c >> 11) & 0x1F) * 255 / 31);
            uint8_t g = (uint8_t)(((c >> 5) & 0x3F) * 255 / 63);
            uint8_t b = (uint8_t)((c & 0x1F) * 255 / 31);
            dstRow[x * 3] = b;
            dstRow[x * 3 + 1] = g;
            dstRow[x * 3 + 2] = r;
        }
    }
    return true;
}

// 5. Resin 3D Printer formats (.ctb, .cbddlp, .photon, .pwmx, .pwma, .pws, .goo)
// Supports Anycubic (pwmx, pwma, pws), ChituBox (ctb, cbddlp, photon), and Elegoo (goo)
bool ExtractResinImage(const uint8_t* data, size_t size, std::vector<uint8_t>& outImage) {
    if (!data || size < 64) return false;

    // A. Anycubic Resin Printers (.pwmx, .pwma, .pws)
    if (size >= 8 && memcmp(data, "ANYCUBIC", 8) == 0) {
        // Find PREVIEW block
        const uint8_t previewTag[7] = {'P', 'R', 'E', 'V', 'I', 'E', 'W'};
        for (size_t i = 0; i + 28 <= size && i < 4096; ++i) {
            if (memcmp(&data[i], previewTag, 7) == 0) {
                uint32_t w = *(const uint32_t*)&data[i + 16];
                uint32_t h = *(const uint32_t*)&data[i + 20];
                uint32_t pOff = *(const uint32_t*)&data[i + 24];
                if (w > 0 && h > 0 && w < 2048 && h < 2048 && pOff >= 24) {
                    size_t rawOffset = i + pOff;
                    size_t rawBytes = (size_t)w * h * 2;
                    if (rawOffset + rawBytes <= size) {
                        return ConvertRgb565ToBmp(&data[rawOffset], w, h, outImage);
                    }
                }
            }
        }
    }

    // B. ChituBox v4 (.ctb) with 0x12fd0107 magic
    if (size >= 352 && *(const uint32_t*)data == 0x12fd0107) {
        uint32_t w = *(const uint32_t*)&data[336];
        uint32_t h = *(const uint32_t*)&data[340];
        uint32_t offset = *(const uint32_t*)&data[344];
        uint32_t totalBytes = *(const uint32_t*)&data[348];
        if (w > 0 && h > 0 && w < 2048 && h < 2048 && totalBytes == w * h * 2) {
            if ((uint64_t)offset + totalBytes <= size) {
                return ConvertRgb565ToBmp(&data[offset], w, h, outImage);
            }
        }
    }

    // C. ChituBox / Photon RLE15 format (.cbddlp, .photon) with 0x12fd0019 magic
    if (size >= 80 && *(const uint32_t*)data == 0x12fd0019) {
        uint32_t p0Off = *(const uint32_t*)&data[60];
        uint32_t p1Off = *(const uint32_t*)&data[72];
        uint32_t chosenOff = (p1Off > 0 && (uint64_t)p1Off + 16 <= size) ? p1Off : p0Off;
        if (chosenOff > 0 && (uint64_t)chosenOff + 16 <= size) {
            uint32_t w = *(const uint32_t*)&data[chosenOff];
            uint32_t h = *(const uint32_t*)&data[chosenOff + 4];
            uint32_t dataOff = *(const uint32_t*)&data[chosenOff + 8];
            uint32_t streamBytes = *(const uint32_t*)&data[chosenOff + 12];
            if (w > 0 && h > 0 && w < 2048 && h < 2048 && (uint64_t)dataOff + streamBytes <= size) {
                // Decode RLE15 into 24-bit BMP
                uint32_t rowSize = ((w * 3 + 3) / 4) * 4;
                uint32_t imageSize = rowSize * h;
                uint32_t fileSize = 54 + imageSize;
                outImage.resize(fileSize);
                uint8_t* hdr = outImage.data();
                hdr[0] = 'B';
                hdr[1] = 'M';
                *(uint32_t*)&hdr[2] = fileSize;
                *(uint32_t*)&hdr[10] = 54;
                *(uint32_t*)&hdr[14] = 40;
                *(int32_t*)&hdr[18] = (int32_t)w;
                *(int32_t*)&hdr[22] = -(int32_t)h;
                *(uint16_t*)&hdr[26] = 1;
                *(uint16_t*)&hdr[28] = 24;
                *(uint32_t*)&hdr[34] = imageSize;

                const uint8_t* stream = &data[dataOff];
                size_t sIdx = 0;
                uint32_t pixIdx = 0;
                uint32_t totalPixels = w * h;
                while (sIdx + 1 < streamBytes && pixIdx < totalPixels) {
                    uint16_t val = stream[sIdx] | (stream[sIdx + 1] << 8);
                    sIdx += 2;
                    uint32_t repeat = 1;
                    uint16_t color = val;
                    if ((val & 0x0020) != 0) {
                        color = (uint16_t)(val & ~0x0020);
                        if (sIdx + 1 < streamBytes) {
                            uint16_t cntWord = stream[sIdx] | (stream[sIdx + 1] << 8);
                            sIdx += 2;
                            repeat = (cntWord & 0x0FFF) + 1;
                        }
                    }
                    uint8_t r = (uint8_t)(((color >> 10) & 0x1F) * 255 / 31);
                    uint8_t g = (uint8_t)(((color >> 5) & 0x1F) * 255 / 31);
                    uint8_t b = (uint8_t)((color & 0x1F) * 255 / 31);
                    for (uint32_t rpt = 0; rpt < repeat && pixIdx < totalPixels; ++rpt) {
                        uint32_t y = pixIdx / w;
                        uint32_t x = pixIdx % w;
                        uint8_t* dst = hdr + 54 + y * rowSize + x * 3;
                        dst[0] = b;
                        dst[1] = g;
                        dst[2] = r;
                        pixIdx++;
                    }
                }
                if (pixIdx >= totalPixels) return true;
            }
        }
    }

    // D. Elegoo .goo V3.0 (big-endian RGB565 previews: 290x290 at 27108, 116x116 at 194)
    if (size >= 27108 + 168200 && memcmp(data, "V3.0", 4) == 0 && data[27106] == '\r' && data[27107] == '\n') {
        const uint32_t w = 290, h = 290;
        const uint32_t rawBytes = w * h * 2;
        std::vector<uint8_t> leBuf(rawBytes);
        for (size_t p = 0; p < rawBytes; p += 2) {
            // Convert big-endian RGB565 to little-endian RGB565 for ConvertRgb565ToBmp
            leBuf[p] = data[27108 + p + 1];
            leBuf[p + 1] = data[27108 + p];
        }
        return ConvertRgb565ToBmp(leBuf.data(), w, h, outImage);
    }
    if (size >= 194 + 26912 && memcmp(data, "V3.0", 4) == 0 && data[27106] == '\r' && data[27107] == '\n') {
        const uint32_t w = 116, h = 116;
        const uint32_t rawBytes = w * h * 2;
        std::vector<uint8_t> leBuf(rawBytes);
        for (size_t p = 0; p < rawBytes; p += 2) {
            leBuf[p] = data[194 + p + 1];
            leBuf[p + 1] = data[194 + p];
        }
        return ConvertRgb565ToBmp(leBuf.data(), w, h, outImage);
    }

    // 1. Scan for embedded PNG signature
    static const uint8_t pngSig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    for (size_t i = 0; i + 8 <= size && i < 128 * 1024; ++i) {
        if (memcmp(&data[i], pngSig, 8) == 0) {
            for (size_t j = i + 8; j + 12 <= size; ++j) {
                if (memcmp(&data[j + 4], "IEND", 4) == 0) {
                    outImage.assign(&data[i], &data[j + 12]);
                    return true;
                }
            }
        }
    }

    // 2. Scan for embedded JPEG SOI marker
    for (size_t i = 0; i + 4 <= size && i < 128 * 1024; ++i) {
        if (data[i] == 0xFF && data[i + 1] == 0xD8 && data[i + 2] == 0xFF) {
            for (size_t j = i + 4; j + 1 < size; ++j) {
                if (data[j] == 0xFF && data[j + 1] == 0xD9) {
                    if (j + 2 - i >= 512) {
                        outImage.assign(&data[i], &data[j + 2]);
                        return true;
                    }
                    break;
                }
            }
        }
    }

    // 3. Scan for embedded BMP (BM header)
    for (size_t i = 0; i + 54 <= size && i < 128 * 1024; ++i) {
        if (data[i] == 'B' && data[i + 1] == 'M') {
            uint32_t bmpSz = *(const uint32_t*)&data[i + 2];
            uint32_t biSz = *(const uint32_t*)&data[i + 14];
            if (biSz == 40 && bmpSz > 54 && i + bmpSz <= size) {
                outImage.assign(&data[i], &data[i + bmpSz]);
                return true;
            }
        }
    }
    return false;
}

// 6. Vectric VCarve / Aspire (.crv, .crv3d)
// OLE CFB compound document containing PreviewData/Preview2D_GIF stream
bool ExtractVectricImage(const uint8_t* data, size_t size, std::vector<uint8_t>& outImage) {
    if (!data || size < 512) return false;

    // Search for Preview2D_GIF directory entry in CFB container
    static const wchar_t kStreamName[] = L"Preview2D_GIF";
    const uint8_t* nameBytes = (const uint8_t*)kStreamName;
    size_t nameByteLen = wcslen(kStreamName) * sizeof(wchar_t);

    for (size_t i = 512; i + 128 <= size && i < 64 * 1024; i += 128) {
        if (memcmp(&data[i], nameBytes, nameByteLen) == 0) {
            uint32_t startSec = *(const uint32_t*)&data[i + 116];
            uint32_t streamSize = *(const uint32_t*)&data[i + 120];
            if (startSec < 0xFFFFFFFE && streamSize > 64 && streamSize < 16 * 1024 * 1024) {
                // Traverse FAT sectors
                outImage.clear();
                outImage.reserve(streamSize);
                uint32_t sec = startSec;
                while (outImage.size() < streamSize && sec < 0xFFFFFFFE) {
                    size_t secOffset = (size_t)(sec + 1) * 512;
                    if (secOffset + 512 > size) break;
                    size_t chunk = (std::min)((size_t)512, (size_t)streamSize - outImage.size());
                    outImage.insert(outImage.end(), &data[secOffset], &data[secOffset + chunk]);
                    // Next sector from FAT (sector 0 is at offset 512)
                    size_t fatEntryOffset = 512 + (size_t)sec * 4;
                    if (fatEntryOffset + 4 > size) break;
                    sec = *(const uint32_t*)&data[fatEntryOffset];
                }
                if (outImage.size() >= streamSize && outImage.size() >= 6 && memcmp(outImage.data(), "GIF", 3) == 0) {
                    return true;
                }
            }
        }
    }

    // Fallback: Scan for PNG signature
    static const uint8_t pngSig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    for (size_t i = 0; i + 8 <= size; ++i) {
        if (memcmp(&data[i], pngSig, 8) == 0) {
            for (size_t j = i + 8; j + 12 <= size; ++j) {
                if (memcmp(&data[j + 4], "IEND", 4) == 0) {
                    size_t len = (j + 12) - i;
                    if (len >= 512) {
                        outImage.assign(&data[i], &data[j + 12]);
                        return true;
                    }
                }
            }
        }
    }
    // Scan for JPEG
    for (size_t i = 0; i + 4 <= size; ++i) {
        if (data[i] == 0xFF && data[i + 1] == 0xD8 && data[i + 2] == 0xFF) {
            for (size_t j = i + 4; j + 1 < size; ++j) {
                if (data[j] == 0xFF && data[j + 1] == 0xD9) {
                    if (j + 2 - i >= 512) {
                        outImage.assign(&data[i], &data[j + 2]);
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

// Implementation macros for standard render functions
#define IMPLEMENT_ARTMISC_RENDER(FormatName, ExtractorFunc)                                                            \
    HRESULT Render##FormatName##StreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {         \
        if (!stream || !outBitmap) return E_INVALIDARG;                                                                \
        *outBitmap = nullptr;                                                                                          \
        std::vector<uint8_t> buf;                                                                                      \
        if (!ReadSourceBytes(nullptr, stream, buf)) return E_FAIL;                                                     \
        std::vector<uint8_t> imgBytes;                                                                                 \
        if (!ExtractorFunc(buf.data(), buf.size(), imgBytes)) return E_FAIL;                                           \
        return DecodeWicImage(imgBytes.data(), imgBytes.size(), width, height, outBitmap);                             \
    }                                                                                                                  \
    HRESULT Render##FormatName##ToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap) {       \
        if (!filePath || !outBitmap) return E_INVALIDARG;                                                              \
        *outBitmap = nullptr;                                                                                          \
        std::vector<uint8_t> buf;                                                                                      \
        if (!ReadSourceBytes(filePath, nullptr, buf)) return E_FAIL;                                                   \
        std::vector<uint8_t> imgBytes;                                                                                 \
        if (!ExtractorFunc(buf.data(), buf.size(), imgBytes)) return E_FAIL;                                           \
        return DecodeWicImage(imgBytes.data(), imgBytes.size(), width, height, outBitmap);                             \
    }                                                                                                                  \
    HRESULT Render##FormatName##StreamToWindow(IStream* stream, HWND hwnd) {                                           \
        if (!stream || !IsWindow(hwnd)) return E_INVALIDARG;                                                           \
        RECT rc{};                                                                                                     \
        GetClientRect(hwnd, &rc);                                                                                      \
        int width = rc.right - rc.left;                                                                                \
        int height = rc.bottom - rc.top;                                                                               \
        if (width <= 0 || height <= 0) return S_OK;                                                                    \
        HBITMAP bitmap = nullptr;                                                                                      \
        HRESULT hr = Render##FormatName##StreamToBitmap(stream, (UINT)width, (UINT)height, &bitmap);                   \
        if (FAILED(hr) || !bitmap) return hr;                                                                          \
        hr = RenderBitmapToWindow(bitmap, hwnd);                                                                       \
        DeleteObject(bitmap);                                                                                          \
        return hr;                                                                                                     \
    }                                                                                                                  \
    HRESULT Render##FormatName##ToWindow(const wchar_t* filePath, HWND hwnd) {                                         \
        if (!filePath || !IsWindow(hwnd)) return E_INVALIDARG;                                                         \
        Microsoft::WRL::ComPtr<IStream> stream;                                                                        \
        HRESULT hr = SHCreateStreamOnFileEx(filePath, STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL, FALSE,  \
                                            nullptr, &stream);                                                         \
        if (FAILED(hr)) return hr;                                                                                     \
        return Render##FormatName##StreamToWindow(stream.Get(), hwnd);                                                 \
    }

IMPLEMENT_ARTMISC_RENDER(LightBurn, ExtractLightBurnImage)
IMPLEMENT_ARTMISC_RENDER(Pdn, ExtractPdnImage)
IMPLEMENT_ARTMISC_RENDER(Affinity, ExtractAffinityImage)
IMPLEMENT_ARTMISC_RENDER(Clip, ExtractClipImage)
IMPLEMENT_ARTMISC_RENDER(Resin, ExtractResinImage)
IMPLEMENT_ARTMISC_RENDER(Vectric, ExtractVectricImage)

} // namespace ShellThumbs
