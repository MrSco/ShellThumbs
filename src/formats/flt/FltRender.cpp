// SPDX-License-Identifier: MIT
// FltRender.cpp: ShellThumbs thumbnail and preview renderer for flt formats.
#include "FltRender.h"
#include "../model3d/Model3DRender.h"
#include "../../common/ZipExtractor.h"
#include <vector>
#include <algorithm>
#include <unordered_map>

namespace {

inline uint16_t ReadBE16(const uint8_t* p) {
    return ((uint16_t)p[0] << 8) | (uint16_t)p[1];
}
inline uint32_t ReadBE32(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}
inline double ReadBE64Float(const uint8_t* p) {
    uint64_t v = ((uint64_t)p[0] << 56) | ((uint64_t)p[1] << 48) | ((uint64_t)p[2] << 40) | ((uint64_t)p[3] << 32) |
                 ((uint64_t)p[4] << 24) | ((uint64_t)p[5] << 16) | ((uint64_t)p[6] << 8) | (uint64_t)p[7];
    double res;
    memcpy(&res, &v, sizeof(res));
    return res;
}

bool ParseFlt(const uint8_t* data, size_t size, MeshData& outMesh) {
    if (!data || size < 4) return false;
    uint16_t firstOpcode = ReadBE16(data);
    if (firstOpcode != 1) return false; // OpenFlight Header opcode is 1

    // Step 1: Find Vertex Palette (Opcode 67)
    size_t paletteOffset = 0;
    size_t paletteEnd = 0;
    size_t pos = 0;
    while (pos + 4 <= size) {
        uint16_t opcode = ReadBE16(data + pos);
        uint16_t length = ReadBE16(data + pos + 2);
        if (length < 4 || pos + length > size) break;

        if (opcode == 67 && length >= 8) {
            paletteOffset = pos;
            uint32_t totalPaletteSize = ReadBE32(data + pos + 4);
            paletteEnd = (std::min)(paletteOffset + (size_t)totalPaletteSize, size);
            break;
        }
        pos += length;
    }

    // Map offset_in_palette -> vertex index in outMesh
    std::unordered_map<uint32_t, uint32_t> paletteMap;
    if (paletteOffset > 0 && paletteEnd > paletteOffset) {
        size_t pCur = paletteOffset + 8;
        while (pCur + 4 <= paletteEnd) {
            uint16_t op = ReadBE16(data + pCur);
            uint16_t rlen = ReadBE16(data + pCur + 2);
            if (rlen < 4 || pCur + rlen > paletteEnd) break;

            uint32_t offsetInPalette = (uint32_t)(pCur - paletteOffset);
            if ((op == 68 || op == 69 || op == 70 || op == 71) && rlen >= 32) {
                double x = ReadBE64Float(data + pCur + 8);
                double y = ReadBE64Float(data + pCur + 16);
                double z = ReadBE64Float(data + pCur + 24);

                DirectX::XMFLOAT3 pt{(float)x, (float)z, (float)-y};
                outMesh.bMin.x = (std::min)(outMesh.bMin.x, pt.x);
                outMesh.bMax.x = (std::max)(outMesh.bMax.x, pt.x);
                outMesh.bMin.y = (std::min)(outMesh.bMin.y, pt.y);
                outMesh.bMax.y = (std::max)(outMesh.bMax.y, pt.y);
                outMesh.bMin.z = (std::min)(outMesh.bMin.z, pt.z);
                outMesh.bMax.z = (std::max)(outMesh.bMax.z, pt.z);

                uint32_t vIdx = (uint32_t)outMesh.vertices.size();
                outMesh.vertices.push_back({pt, {0, 1, 0}});
                paletteMap[offsetInPalette] = vIdx;
            }
            pCur += rlen;
        }
    }

    // Step 2: Traverse records and collect Vertex Lists (Opcode 72)
    pos = 0;
    while (pos + 4 <= size) {
        uint16_t opcode = ReadBE16(data + pos);
        uint16_t length = ReadBE16(data + pos + 2);
        if (length < 4 || pos + length > size) break;

        if (opcode == 72 && length >= 8) {
            std::vector<uint32_t> poly;
            for (size_t o = pos + 4; o + 4 <= pos + length; o += 4) {
                uint32_t vOffset = ReadBE32(data + o);
                auto it = paletteMap.find(vOffset);
                if (it != paletteMap.end()) {
                    poly.push_back(it->second);
                }
            }
            if (poly.size() >= 3) {
                for (size_t k = 1; k + 1 < poly.size(); ++k) {
                    outMesh.indices.push_back(poly[0]);
                    outMesh.indices.push_back(poly[k]);
                    outMesh.indices.push_back(poly[k + 1]);
                }
            }
        }
        pos += length;
    }

    if (outMesh.vertices.empty() || outMesh.indices.empty()) return false;
    GenerateMeshNormals(outMesh);
    return true;
}

} // namespace

HRESULT RenderFltStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!stream || !outBitmap) return E_INVALIDARG;
    std::vector<uint8_t> buf;
    if (!ShellThumbs::ReadSourceBytes(nullptr, stream, buf)) return E_FAIL;
    MeshData mesh;
    if (!ParseFlt(buf.data(), buf.size(), mesh)) return E_FAIL;
    return RenderMeshDataToBitmap(mesh, width, height, outBitmap);
}

HRESULT RenderFltToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!filePath || !outBitmap) return E_INVALIDARG;
    std::vector<uint8_t> buf;
    if (!ShellThumbs::ReadSourceBytes(filePath, nullptr, buf)) return E_FAIL;
    MeshData mesh;
    if (!ParseFlt(buf.data(), buf.size(), mesh)) return E_FAIL;
    return RenderMeshDataToBitmap(mesh, width, height, outBitmap);
}

HRESULT RenderFltStreamToWindow(IStream* stream, HWND hwnd) {
    if (!stream || !IsWindow(hwnd)) return E_INVALIDARG;
    std::vector<uint8_t> buf;
    if (!ShellThumbs::ReadSourceBytes(nullptr, stream, buf)) return E_FAIL;
    MeshData mesh;
    if (!ParseFlt(buf.data(), buf.size(), mesh)) return E_FAIL;
    return RenderMeshDataToWindow(mesh, hwnd);
}

HRESULT RenderFltToWindow(const wchar_t* filePath, HWND hwnd) {
    if (!filePath || !IsWindow(hwnd)) return E_INVALIDARG;
    std::vector<uint8_t> buf;
    if (!ShellThumbs::ReadSourceBytes(filePath, nullptr, buf)) return E_FAIL;
    MeshData mesh;
    if (!ParseFlt(buf.data(), buf.size(), mesh)) return E_FAIL;
    return RenderMeshDataToWindow(mesh, hwnd);
}
