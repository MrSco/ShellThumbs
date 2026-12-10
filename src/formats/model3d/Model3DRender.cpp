// SPDX-License-Identifier: MIT
// Model3DRender.cpp: ShellThumbs thumbnail and preview renderer for model3d formats.
#include "Model3DRender.h"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <windowsx.h>
#include <d3d11.h>
#include <directxmath.h>
#include <vector>
#include <string>
#include <algorithm>
#include <mutex>
#include <cmath>
#include <unordered_map>
#include <unordered_set>
#include <sstream>
#include "MeshVS.h"
#include "MeshPS.h"
extern "C" {
#include "puff.h"
}

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "crypt32.lib")
#include <wincrypt.h>

using namespace DirectX;

namespace {

struct ConstantBufferData {
    XMMATRIX worldViewProj;
    XMMATRIX world;
    XMFLOAT4 lightDir;
    XMFLOAT4 cameraPos;
    XMFLOAT4 baseColor;
};

static bool ReadFullStream(IStream* stream, std::vector<uint8_t>& outBuf, size_t maxBytes = 250 * 1024 * 1024) {
    if (!stream) return false;
    STATSTG stat{};
    if (FAILED(stream->Stat(&stat, STATFLAG_NONAME))) return false;
    size_t sz = (size_t)stat.cbSize.QuadPart;
    if (sz == 0 || sz > maxBytes) return false;

    outBuf.resize(sz);
    LARGE_INTEGER zero{};
    stream->Seek(zero, STREAM_SEEK_SET, nullptr);

    size_t totalRead = 0;
    while (totalRead < sz) {
        ULONG read = 0;
        HRESULT hr = stream->Read(outBuf.data() + totalRead, (ULONG)(sz - totalRead), &read);
        if (FAILED(hr) || read == 0) break;
        totalRead += read;
    }
    if (totalRead == 0) return false;
    outBuf.resize(totalRead);
    return true;
}

static bool ParseObjBuffer(const char* pData, size_t fSize, MeshData& outMesh) {
    if (!pData || fSize == 0) return false;

    std::vector<XMFLOAT3> positions;
    size_t estimatedVerts = (std::clamp)(fSize / 64, (size_t)16, (size_t)256000);
    positions.reserve(estimatedVerts);
    outMesh.indices.reserve(estimatedVerts * 2);

    const char* p = pData;
    const char* end = pData + fSize;

    while (p < end) {
        while (p < end && (*p == ' ' || *p == '\t'))
            ++p;
        if (p >= end) break;

        if (p[0] == 'v' && p[1] == ' ') {
            p += 2;
            char* next = nullptr;
            float x = strtof(p, &next);
            p = next;
            float y = strtof(p, &next);
            p = next;
            float z = strtof(p, &next);
            p = next;
            positions.emplace_back(x, y, z);
            if (x < outMesh.bMin.x) outMesh.bMin.x = x;
            if (x > outMesh.bMax.x) outMesh.bMax.x = x;
            if (y < outMesh.bMin.y) outMesh.bMin.y = y;
            if (y > outMesh.bMax.y) outMesh.bMax.y = y;
            if (z < outMesh.bMin.z) outMesh.bMin.z = z;
            if (z > outMesh.bMax.z) outMesh.bMax.z = z;
        } else if (p[0] == 'f' && p[1] == ' ') {
            p += 2;
            uint32_t faceVerts[8];
            int faceVertCount = 0;

            while (p < end && *p != '\n' && *p != '\r') {
                while (p < end && (*p == ' ' || *p == '\t'))
                    ++p;
                if (p >= end || *p == '\n' || *p == '\r') break;

                char* next = nullptr;
                long vIdx = strtol(p, &next, 10);
                p = next;
                if (vIdx > 0) {
                    if (faceVertCount < 8) faceVerts[faceVertCount++] = (uint32_t)(vIdx - 1);
                } else if (vIdx < 0) {
                    // Relative negative index
                    long realIdx = (long)positions.size() + vIdx;
                    if (realIdx >= 0 && faceVertCount < 8) faceVerts[faceVertCount++] = (uint32_t)realIdx;
                }

                while (p < end && *p != ' ' && *p != '\t' && *p != '\n' && *p != '\r')
                    ++p;
            }

            if (faceVertCount >= 3) {
                for (int t = 1; t + 1 < faceVertCount; ++t) {
                    outMesh.indices.push_back(faceVerts[0]);
                    outMesh.indices.push_back(faceVerts[t]);
                    outMesh.indices.push_back(faceVerts[t + 1]);
                }
            }
        }

        while (p < end && *p != '\n')
            ++p;
        if (p < end && *p == '\n') ++p;
    }

    if (positions.empty() || outMesh.indices.empty()) return false;

    // Convert Z-up PLY meshes (e.g. Blender/CAD exports) to Y-up when Z is clearly the vertical axis
    if (!outMesh.vertices.empty()) {
        float minY = outMesh.vertices[0].pos.y, maxY = minY;
        float minZ = outMesh.vertices[0].pos.z, maxZ = minZ;
        for (const auto& v : outMesh.vertices) {
            if (v.pos.y < minY) minY = v.pos.y;
            if (v.pos.y > maxY) maxY = v.pos.y;
            if (v.pos.z < minZ) minZ = v.pos.z;
            if (v.pos.z > maxZ) maxZ = v.pos.z;
        }
        if ((maxZ - minZ) > (maxY - minY) * 0.85f) {
            for (auto& v : outMesh.vertices) {
                float y = v.pos.y;
                v.pos.y = v.pos.z;
                v.pos.z = -y;
            }
        }
    }

    // Compute normals
    std::vector<XMVECTOR> accNormals(positions.size(), XMVectorZero());
    for (size_t i = 0; i + 2 < outMesh.indices.size(); i += 3) {
        uint32_t i0 = outMesh.indices[i];
        uint32_t i1 = outMesh.indices[i + 1];
        uint32_t i2 = outMesh.indices[i + 2];
        if (i0 < positions.size() && i1 < positions.size() && i2 < positions.size()) {
            XMVECTOR p0 = XMLoadFloat3(&positions[i0]);
            XMVECTOR p1 = XMLoadFloat3(&positions[i1]);
            XMVECTOR p2 = XMLoadFloat3(&positions[i2]);
            XMVECTOR fn = XMVector3Cross(XMVectorSubtract(p1, p0), XMVectorSubtract(p2, p0));
            accNormals[i0] = XMVectorAdd(accNormals[i0], fn);
            accNormals[i1] = XMVectorAdd(accNormals[i1], fn);
            accNormals[i2] = XMVectorAdd(accNormals[i2], fn);
        }
    }

    outMesh.vertices.resize(positions.size());
    for (size_t i = 0; i < positions.size(); ++i) {
        outMesh.vertices[i].pos = positions[i];
        XMVECTOR n = XMVector3Normalize(accNormals[i]);
        if (XMVector3Equal(n, XMVectorZero())) n = XMVectorSet(0, 1, 0, 0);
        XMStoreFloat3(&outMesh.vertices[i].normal, n);
    }

    return true;
}

static bool LoadObjFile(LPCWSTR path, MeshData& outMesh) {
    HANDLE hFile =
        CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return false;

    DWORD fSize = GetFileSize(hFile, nullptr);
    if (fSize == 0 || fSize == INVALID_FILE_SIZE) {
        CloseHandle(hFile);
        return false;
    }

    HANDLE hMap = CreateFileMappingW(hFile, nullptr, PAGE_READONLY, 0, 0, nullptr);
    if (!hMap) {
        CloseHandle(hFile);
        return false;
    }
    const char* pData = (const char*)MapViewOfFile(hMap, FILE_MAP_READ, 0, 0, 0);
    if (!pData) {
        CloseHandle(hMap);
        CloseHandle(hFile);
        return false;
    }

    bool ok = ParseObjBuffer(pData, fSize, outMesh);

    UnmapViewOfFile(pData);
    CloseHandle(hMap);
    CloseHandle(hFile);
    return ok;
}

static bool LoadObjStream(IStream* stream, MeshData& outMesh) {
    std::vector<uint8_t> buf;
    if (!ReadFullStream(stream, buf)) return false;
    return ParseObjBuffer((const char*)buf.data(), buf.size(), outMesh);
}

static bool ParseFbxAscii(const char* data, size_t size, MeshData& outMesh) {
    std::string text(data, size);
    size_t pos = 0;
    while ((pos = text.find("Vertices:", pos)) != std::string::npos) {
        size_t aPos = text.find("a:", pos);
        size_t closeBrace = (aPos != std::string::npos) ? text.find('}', aPos) : std::string::npos;
        if (aPos == std::string::npos || closeBrace == std::string::npos) break;

        uint32_t vertexBase = (uint32_t)outMesh.vertices.size();
        {
            const char* p = text.c_str() + aPos + 2;
            const char* end = text.c_str() + closeBrace;
            while (p < end) {
                while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n' || *p == ','))
                    ++p;
                if (p >= end) break;
                char* np = nullptr;
                float x = (float)strtod(p, &np);
                if (np == p) break;
                p = np;
                while (p < end && (*p == ' ' || *p == ',' || *p == '\t' || *p == '\r' || *p == '\n'))
                    ++p;
                float y = (float)strtod(p, &np);
                if (np == p) break;
                p = np;
                while (p < end && (*p == ' ' || *p == ',' || *p == '\t' || *p == '\r' || *p == '\n'))
                    ++p;
                float z = (float)strtod(p, &np);
                if (np == p) break;
                p = np;
                outMesh.bMin.x = (std::min)(outMesh.bMin.x, x);
                outMesh.bMax.x = (std::max)(outMesh.bMax.x, x);
                outMesh.bMin.y = (std::min)(outMesh.bMin.y, y);
                outMesh.bMax.y = (std::max)(outMesh.bMax.y, y);
                outMesh.bMin.z = (std::min)(outMesh.bMin.z, z);
                outMesh.bMax.z = (std::max)(outMesh.bMax.z, z);
                outMesh.vertices.push_back({{x, y, z}, {0, 1, 0}});
            }
        }

        size_t pviPos = text.find("PolygonVertexIndex:", closeBrace);
        size_t nextVerts = text.find("Vertices:", closeBrace);
        if (pviPos != std::string::npos && (nextVerts == std::string::npos || pviPos < nextVerts)) {
            size_t pa = text.find("a:", pviPos);
            size_t pClose = (pa != std::string::npos) ? text.find('}', pa) : std::string::npos;
            if (pa != std::string::npos && pClose != std::string::npos) {
                const char* p = text.c_str() + pa + 2;
                const char* end = text.c_str() + pClose;
                std::vector<uint32_t> poly;
                while (p < end) {
                    while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n' || *p == ','))
                        ++p;
                    if (p >= end) break;
                    char* np = nullptr;
                    long idx = strtol(p, &np, 10);
                    if (np == p) break;
                    p = np;
                    bool endPoly = (idx < 0);
                    uint32_t uidx = (uint32_t)(endPoly ? (~idx) : idx);
                    if (vertexBase + uidx < outMesh.vertices.size()) poly.push_back(vertexBase + uidx);
                    if (endPoly) {
                        for (size_t k = 1; k + 1 < poly.size(); ++k) {
                            outMesh.indices.push_back(poly[0]);
                            outMesh.indices.push_back(poly[k]);
                            outMesh.indices.push_back(poly[k + 1]);
                        }
                        poly.clear();
                    }
                }
            }
        }
        pos = closeBrace + 1;
    }
    if (outMesh.vertices.empty() || outMesh.indices.empty()) return false;
    GenerateMeshNormals(outMesh);
    return true;
}

static bool ParseFbxBuffer(const uint8_t* pData, size_t fSize, MeshData& outMesh) {
    if (!pData || fSize < 100) return false;

    if (memcmp(pData, "Kaydara FBX Binary  \0\x1a\0", 23) != 0) {
        return ParseFbxAscii((const char*)pData, fSize, outMesh);
    }

    std::vector<XMFLOAT3> allPositions;
    allPositions.reserve(128000);
    outMesh.indices.clear();
    outMesh.indices.reserve(256000);
    outMesh.bMin = XMFLOAT3(1e9f, 1e9f, 1e9f);
    outMesh.bMax = XMFLOAT3(-1e9f, -1e9f, -1e9f);

    size_t pos = 27;
    while (pos + 30 < fSize) {
        // Find "Vertices" node
        size_t vOffset = (size_t)-1;
        for (size_t i = pos; i + 20 < fSize; ++i) {
            if (pData[i - 1] == 8 && memcmp(pData + i, "Vertices", 8) == 0) {
                vOffset = i;
                break;
            }
        }
        if (vOffset == (size_t)-1) break;

        // Find "PolygonVertexIndex" node
        size_t idxOffset = (size_t)-1;
        for (size_t i = vOffset + 8; i + 30 < fSize; ++i) {
            if (pData[i - 1] == 8 && memcmp(pData + i, "Vertices", 8) == 0) {
                break; // Another Vertices node appeared before PolygonVertexIndex
            }
            if (pData[i - 1] == 18 && memcmp(pData + i, "PolygonVertexIndex", 18) == 0) {
                idxOffset = i;
                break;
            }
        }

        if (idxOffset == (size_t)-1) {
            pos = vOffset + 8;
            continue;
        }

        // 1. Unpack Vertices
        size_t propV = vOffset + 8;
        if (propV + 13 > fSize) break;
        char vType = (char)pData[propV];
        uint32_t vArrLen = *(const uint32_t*)(pData + propV + 1);
        uint32_t vEnc = *(const uint32_t*)(pData + propV + 5);
        uint32_t vCompLen = *(const uint32_t*)(pData + propV + 9);
        const uint8_t* vRaw = pData + propV + 13;

        size_t elemSize = (vType == 'd') ? 8 : 4;
        if (vArrLen > 15'000'000U) break;
        size_t vertBytes = (size_t)vArrLen * elemSize;
        if (vEnc == 1 && (vCompLen < 2 || propV + 13 + (size_t)vCompLen > fSize)) break;
        if (vEnc == 0 && propV + 13 + vertBytes > fSize) break;

        std::vector<uint8_t> uncompV;
        const uint8_t* vSource = vRaw;
        if (vEnc == 1) {
            uncompV.resize(vertBytes);
            unsigned long dLen = (unsigned long)vertBytes;
            unsigned long sLen = vCompLen - 2;
            if (puff(uncompV.data(), &dLen, vRaw + 2, &sLen) != 0) {
                pos = idxOffset + 18;
                continue;
            }
            vSource = uncompV.data();
        }

        uint32_t baseVertex = (uint32_t)allPositions.size();
        size_t numVerts = vArrLen / 3;
        allPositions.resize(baseVertex + numVerts);

        if (vType == 'd') {
            const double* src = (const double*)vSource;
            for (size_t i = 0; i < numVerts; ++i) {
                float rawX = (float)src[i * 3 + 0];
                float rawY = (float)src[i * 3 + 1];
                float rawZ = (float)src[i * 3 + 2];
                // Rotate FBX coordinates to upright vertical orientation (Y'=-Z, Z'=Y)
                float x = rawX;
                float y = -rawZ;
                float z = rawY;
                allPositions[baseVertex + i] = XMFLOAT3(x, y, z);
                if (x < outMesh.bMin.x) outMesh.bMin.x = x;
                if (x > outMesh.bMax.x) outMesh.bMax.x = x;
                if (y < outMesh.bMin.y) outMesh.bMin.y = y;
                if (y > outMesh.bMax.y) outMesh.bMax.y = y;
                if (z < outMesh.bMin.z) outMesh.bMin.z = z;
                if (z > outMesh.bMax.z) outMesh.bMax.z = z;
            }
        } else {
            const float* src = (const float*)vSource;
            for (size_t i = 0; i < numVerts; ++i) {
                float rawX = src[i * 3 + 0];
                float rawY = src[i * 3 + 1];
                float rawZ = src[i * 3 + 2];
                // Rotate FBX coordinates to upright vertical orientation (Y'=-Z, Z'=Y)
                float x = rawX;
                float y = -rawZ;
                float z = rawY;
                allPositions[baseVertex + i] = XMFLOAT3(x, y, z);
                if (x < outMesh.bMin.x) outMesh.bMin.x = x;
                if (x > outMesh.bMax.x) outMesh.bMax.x = x;
                if (y < outMesh.bMin.y) outMesh.bMin.y = y;
                if (y > outMesh.bMax.y) outMesh.bMax.y = y;
                if (z < outMesh.bMin.z) outMesh.bMin.z = z;
                if (z > outMesh.bMax.z) outMesh.bMax.z = z;
            }
        }

        // 2. Unpack PolygonVertexIndex
        size_t propIdx = idxOffset + 18;
        if (propIdx + 13 > fSize) break;
        uint32_t iArrLen = *(const uint32_t*)(pData + propIdx + 1);
        uint32_t iEnc = *(const uint32_t*)(pData + propIdx + 5);
        uint32_t iCompLen = *(const uint32_t*)(pData + propIdx + 9);
        const uint8_t* iRaw = pData + propIdx + 13;

        if (iArrLen > 15'000'000U) break;
        if (iEnc == 1 && (iCompLen < 2 || propIdx + 13 + (size_t)iCompLen > fSize)) break;
        if (iEnc == 0 && propIdx + 13 + (size_t)iArrLen * sizeof(int32_t) > fSize) break;

        std::vector<int32_t> polyIndices(iArrLen);
        if (iEnc == 1) {
            unsigned long dLen = iArrLen * sizeof(int32_t);
            unsigned long sLen = iCompLen - 2;
            if (puff((uint8_t*)polyIndices.data(), &dLen, iRaw + 2, &sLen) != 0) {
                pos = idxOffset + 18;
                continue;
            }
        } else {
            memcpy(polyIndices.data(), iRaw, (size_t)iArrLen * sizeof(int32_t));
        }

        std::vector<uint32_t> curPoly;
        curPoly.reserve(8);
        bool badIndex = false;
        for (int32_t idx : polyIndices) {
            bool isLast = (idx < 0);
            uint32_t realIdx = (uint32_t)(isLast ? (-idx - 1) : idx);
            if (realIdx >= numVerts) {
                badIndex = true;
                break;
            }
            curPoly.push_back(baseVertex + realIdx);
            if (isLast) {
                if (curPoly.size() >= 3) {
                    for (size_t t = 1; t + 1 < curPoly.size(); ++t) {
                        outMesh.indices.push_back(curPoly[0]);
                        outMesh.indices.push_back(curPoly[t]);
                        outMesh.indices.push_back(curPoly[t + 1]);
                    }
                }
                curPoly.clear();
            }
        }
        if (badIndex) break;

        pos = propIdx + 13 + (iEnc == 1 ? iCompLen : iArrLen * 4);
    }

    if (allPositions.empty() || outMesh.indices.empty()) return false;

    // Convert Z-up PLY meshes (e.g. Blender/CAD exports) to Y-up when Z is clearly the vertical axis
    if (!outMesh.vertices.empty()) {
        float minY = outMesh.vertices[0].pos.y, maxY = minY;
        float minZ = outMesh.vertices[0].pos.z, maxZ = minZ;
        for (const auto& v : outMesh.vertices) {
            if (v.pos.y < minY) minY = v.pos.y;
            if (v.pos.y > maxY) maxY = v.pos.y;
            if (v.pos.z < minZ) minZ = v.pos.z;
            if (v.pos.z > maxZ) maxZ = v.pos.z;
        }
        if ((maxZ - minZ) > (maxY - minY) * 0.85f) {
            for (auto& v : outMesh.vertices) {
                float y = v.pos.y;
                v.pos.y = v.pos.z;
                v.pos.z = -y;
            }
        }
    }

    // Compute normals across all meshes
    std::vector<XMVECTOR> accNormals(allPositions.size(), XMVectorZero());
    for (size_t i = 0; i + 2 < outMesh.indices.size(); i += 3) {
        uint32_t i0 = outMesh.indices[i];
        uint32_t i1 = outMesh.indices[i + 1];
        uint32_t i2 = outMesh.indices[i + 2];
        if (i0 < allPositions.size() && i1 < allPositions.size() && i2 < allPositions.size()) {
            XMVECTOR p0 = XMLoadFloat3(&allPositions[i0]);
            XMVECTOR p1 = XMLoadFloat3(&allPositions[i1]);
            XMVECTOR p2 = XMLoadFloat3(&allPositions[i2]);
            XMVECTOR fn = XMVector3Cross(XMVectorSubtract(p1, p0), XMVectorSubtract(p2, p0));
            accNormals[i0] = XMVectorAdd(accNormals[i0], fn);
            accNormals[i1] = XMVectorAdd(accNormals[i1], fn);
            accNormals[i2] = XMVectorAdd(accNormals[i2], fn);
        }
    }

    outMesh.vertices.resize(allPositions.size());
    for (size_t i = 0; i < allPositions.size(); ++i) {
        outMesh.vertices[i].pos = allPositions[i];
        XMVECTOR n = XMVector3Normalize(accNormals[i]);
        if (XMVector3Equal(n, XMVectorZero())) n = XMVectorSet(0, 1, 0, 0);
        XMStoreFloat3(&outMesh.vertices[i].normal, n);
    }

    return true;
}

static bool LoadFbxFile(LPCWSTR path, MeshData& outMesh) {
    HANDLE hFile =
        CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return false;

    DWORD fSize = GetFileSize(hFile, nullptr);
    if (fSize < 100 || fSize == INVALID_FILE_SIZE) {
        CloseHandle(hFile);
        return false;
    }

    HANDLE hMap = CreateFileMappingW(hFile, nullptr, PAGE_READONLY, 0, 0, nullptr);
    if (!hMap) {
        CloseHandle(hFile);
        return false;
    }
    const uint8_t* pData = (const uint8_t*)MapViewOfFile(hMap, FILE_MAP_READ, 0, 0, 0);
    if (!pData) {
        CloseHandle(hMap);
        CloseHandle(hFile);
        return false;
    }

    bool ok = ParseFbxBuffer(pData, fSize, outMesh);

    UnmapViewOfFile(pData);
    CloseHandle(hMap);
    CloseHandle(hFile);
    return ok;
}

static bool LoadFbxStream(IStream* stream, MeshData& outMesh) {
    std::vector<uint8_t> buf;
    if (!ReadFullStream(stream, buf) || buf.size() < 100) return false;
    return ParseFbxBuffer(buf.data(), buf.size(), outMesh);
}

} // namespace

// ─────────────────────────────────────────────────────────────────────────────
// Direct3D 11 Renderer
// ─────────────────────────────────────────────────────────────────────────────
static std::mutex g_d3dMutex;

void GenerateMeshNormals(MeshData& mesh) {
    if (mesh.vertices.empty() || mesh.indices.empty()) return;
    std::vector<XMVECTOR> accNormals(mesh.vertices.size(), XMVectorZero());
    for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        uint32_t i0 = mesh.indices[i];
        uint32_t i1 = mesh.indices[i + 1];
        uint32_t i2 = mesh.indices[i + 2];
        if (i0 < mesh.vertices.size() && i1 < mesh.vertices.size() && i2 < mesh.vertices.size()) {
            XMVECTOR p0 = XMLoadFloat3(&mesh.vertices[i0].pos);
            XMVECTOR p1 = XMLoadFloat3(&mesh.vertices[i1].pos);
            XMVECTOR p2 = XMLoadFloat3(&mesh.vertices[i2].pos);
            XMVECTOR fn = XMVector3Cross(XMVectorSubtract(p1, p0), XMVectorSubtract(p2, p0));
            accNormals[i0] = XMVectorAdd(accNormals[i0], fn);
            accNormals[i1] = XMVectorAdd(accNormals[i1], fn);
            accNormals[i2] = XMVectorAdd(accNormals[i2], fn);
        }
    }
    for (size_t i = 0; i < mesh.vertices.size(); ++i) {
        XMVECTOR n = XMVector3Normalize(accNormals[i]);
        if (XMVector3Equal(n, XMVectorZero())) n = XMVectorSet(0, 1, 0, 0);
        XMStoreFloat3(&mesh.vertices[i].normal, n);
    }
}

static ID3D11Device* s_d3dDevice = nullptr;
static ID3D11DeviceContext* s_d3dContext = nullptr;
static ID3D11VertexShader* s_meshVS = nullptr;
static ID3D11PixelShader* s_meshPS = nullptr;
static ID3D11InputLayout* s_meshLayout = nullptr;
static ID3D11RasterizerState* s_meshRS = nullptr;
static ID3D11DepthStencilState* s_meshDSS = nullptr;
static ID3D11Buffer* s_meshCB = nullptr;
static UINT s_msaaQuality = 0;
static UINT s_sampleCount = 1;

static bool EnsureD3DPipeline() {
    if (s_d3dDevice && s_d3dContext) return true;

    UINT createFlags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    D3D_FEATURE_LEVEL featureLevels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};

    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, createFlags, featureLevels, 3,
                                   D3D11_SDK_VERSION, &s_d3dDevice, nullptr, &s_d3dContext);
    if (FAILED(hr)) {
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, createFlags, featureLevels, 3, D3D11_SDK_VERSION,
                               &s_d3dDevice, nullptr, &s_d3dContext);
    }
    if (FAILED(hr) || !s_d3dDevice || !s_d3dContext) return false;

    s_msaaQuality = 0;
    s_sampleCount = 1;
    if (SUCCEEDED(s_d3dDevice->CheckMultisampleQualityLevels(DXGI_FORMAT_B8G8R8A8_UNORM, 4, &s_msaaQuality)) &&
        s_msaaQuality > 0) {
        s_sampleCount = 4;
        s_msaaQuality = s_msaaQuality - 1;
    }

    s_d3dDevice->CreateVertexShader(g_MeshVS, sizeof(g_MeshVS), nullptr, &s_meshVS);
    s_d3dDevice->CreatePixelShader(g_MeshPS, sizeof(g_MeshPS), nullptr, &s_meshPS);

    D3D11_INPUT_ELEMENT_DESC layoutDesc[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0}};
    s_d3dDevice->CreateInputLayout(layoutDesc, 2, g_MeshVS, sizeof(g_MeshVS), &s_meshLayout);

    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    rd.MultisampleEnable = (s_sampleCount > 1);
    rd.AntialiasedLineEnable = (s_sampleCount > 1);
    s_d3dDevice->CreateRasterizerState(&rd, &s_meshRS);

    D3D11_DEPTH_STENCIL_DESC dsd{};
    dsd.DepthEnable = TRUE;
    dsd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
    dsd.DepthFunc = D3D11_COMPARISON_LESS;
    s_d3dDevice->CreateDepthStencilState(&dsd, &s_meshDSS);

    D3D11_BUFFER_DESC cbd{};
    cbd.Usage = D3D11_USAGE_DEFAULT;
    cbd.ByteWidth = sizeof(ConstantBufferData);
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    s_d3dDevice->CreateBuffer(&cbd, nullptr, &s_meshCB);

    return true;
}

HRESULT RenderMeshDataToBitmap(const MeshData& mesh, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!outBitmap || width == 0 || height == 0 || mesh.vertices.empty() || mesh.indices.empty()) return E_INVALIDARG;
    *outBitmap = nullptr;

    std::lock_guard<std::mutex> lock(g_d3dMutex);

    if (!EnsureD3DPipeline()) return E_FAIL;

    ID3D11Device* device = s_d3dDevice;
    ID3D11DeviceContext* context = s_d3dContext;
    UINT sampleCount = s_sampleCount;
    UINT msaaQuality = s_msaaQuality;

    // Render target texture (MSAA)
    D3D11_TEXTURE2D_DESC td{};
    td.Width = width;
    td.Height = height;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = sampleCount;
    td.SampleDesc.Quality = msaaQuality;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET;
    ID3D11Texture2D* rtTexture = nullptr;
    HRESULT hr = device->CreateTexture2D(&td, nullptr, &rtTexture);
    if (FAILED(hr)) return hr;

    ID3D11RenderTargetView* rtv = nullptr;
    device->CreateRenderTargetView(rtTexture, nullptr, &rtv);

    // Depth buffer (MSAA matching)
    D3D11_TEXTURE2D_DESC dtd = td;
    dtd.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
    dtd.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    ID3D11Texture2D* depthTexture = nullptr;
    device->CreateTexture2D(&dtd, nullptr, &depthTexture);

    ID3D11DepthStencilView* dsv = nullptr;
    device->CreateDepthStencilView(depthTexture, nullptr, &dsv);

    // Resolve texture (1x sample) if MSAA used
    ID3D11Texture2D* resolveTexture = nullptr;
    if (sampleCount > 1) {
        D3D11_TEXTURE2D_DESC rtd = td;
        rtd.SampleDesc.Count = 1;
        rtd.SampleDesc.Quality = 0;
        device->CreateTexture2D(&rtd, nullptr, &resolveTexture);
    }

    // Staging texture (1x sample, CPU readable)
    D3D11_TEXTURE2D_DESC std_desc = td;
    std_desc.SampleDesc.Count = 1;
    std_desc.SampleDesc.Quality = 0;
    std_desc.Usage = D3D11_USAGE_STAGING;
    std_desc.BindFlags = 0;
    std_desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ID3D11Texture2D* stagingTexture = nullptr;
    device->CreateTexture2D(&std_desc, nullptr, &stagingTexture);

    D3D11_BUFFER_DESC vbd{};
    vbd.Usage = D3D11_USAGE_DEFAULT;
    vbd.ByteWidth = (UINT)(mesh.vertices.size() * sizeof(Vertex3D));
    vbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA vInitData{mesh.vertices.data(), 0, 0};
    ID3D11Buffer* vb = nullptr;
    device->CreateBuffer(&vbd, &vInitData, &vb);

    D3D11_BUFFER_DESC ibd{};
    ibd.Usage = D3D11_USAGE_DEFAULT;
    ibd.ByteWidth = (UINT)(mesh.indices.size() * sizeof(uint32_t));
    ibd.BindFlags = D3D11_BIND_INDEX_BUFFER;
    D3D11_SUBRESOURCE_DATA iInitData{mesh.indices.data(), 0, 0};
    ID3D11Buffer* ib = nullptr;
    device->CreateBuffer(&ibd, &iInitData, &ib);

    // Exact Bounding Box Corner Projection for Automatic Camera Framing & Scaling
    XMFLOAT3 bMin = mesh.bMin;
    XMFLOAT3 bMax = mesh.bMax;
    if ((bMin.x > bMax.x || (bMax.x - bMin.x) < 1e-4f || !std::isfinite(bMin.x) || !std::isfinite(bMax.x)) &&
        !mesh.vertices.empty()) {
        bMin = {1e9f, 1e9f, 1e9f};
        bMax = {-1e9f, -1e9f, -1e9f};
        for (const auto& v : mesh.vertices) {
            if (std::isfinite(v.pos.x) && std::isfinite(v.pos.y) && std::isfinite(v.pos.z)) {
                bMin.x = (std::min)(bMin.x, v.pos.x);
                bMax.x = (std::max)(bMax.x, v.pos.x);
                bMin.y = (std::min)(bMin.y, v.pos.y);
                bMax.y = (std::max)(bMax.y, v.pos.y);
                bMin.z = (std::min)(bMin.z, v.pos.z);
                bMax.z = (std::max)(bMax.z, v.pos.z);
            }
        }
    }

    if (!std::isfinite(bMin.x) || !std::isfinite(bMin.y) || !std::isfinite(bMin.z) || !std::isfinite(bMax.x) ||
        !std::isfinite(bMax.y) || !std::isfinite(bMax.z) || bMin.x >= bMax.x) {
        bMin = {-1.0f, -1.0f, -1.0f};
        bMax = {1.0f, 1.0f, 1.0f};
    }

    float maxExtent =
        (std::max)({fabsf(bMin.x), fabsf(bMin.y), fabsf(bMin.z), fabsf(bMax.x), fabsf(bMax.y), fabsf(bMax.z)});
    if (!std::isfinite(maxExtent) || maxExtent < 1e-4f) {
        bMin = {-1.0f, -1.0f, -1.0f};
        bMax = {1.0f, 1.0f, 1.0f};
    } else if (maxExtent > 1e5f) {
        float rescale = 1e5f / maxExtent;
        bMin.x *= rescale;
        bMin.y *= rescale;
        bMin.z *= rescale;
        bMax.x *= rescale;
        bMax.y *= rescale;
        bMax.z *= rescale;
    }

    float centerX = (bMin.x + bMax.x) * 0.5f;
    float centerY = (bMin.y + bMax.y) * 0.5f;
    float centerZ = (bMin.z + bMax.z) * 0.5f;

    XMMATRIX world = XMMatrixTranslation(-centerX, -centerY, -centerZ);

    // Standard CAD isometric / 3-quarter view: 35 degrees azimuth, 28 degrees elevation
    // Matches CAD standard home views (Inventor, SolidWorks, ConsystoFiles)
    // Camera is placed at front-right-above (+X, +Y, -Z) looking toward model origin
    float yaw = XMConvertToRadians(35.0f);
    float pitch = XMConvertToRadians(28.0f);

    float dirX = cosf(pitch) * sinf(yaw);
    float dirY = sinf(pitch);
    float dirZ = cosf(pitch) * cosf(yaw);

    float camDist = 1000.0f;
    XMVECTOR eye = XMVectorSet(dirX * camDist, dirY * camDist, dirZ * camDist, 1.0f);
    XMVECTOR target = XMVectorZero();
    XMVECTOR up = XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
    XMMATRIX view = XMMatrixLookAtLH(eye, target, up);

    // Tight projected silhouette calculation in camera view space
    XMMATRIX wv = world * view;
    float minX = 1e9f, maxX = -1e9f;
    float minY = 1e9f, maxY = -1e9f;
    float minZ = 1e9f, maxZ = -1e9f;

    size_t vCount = mesh.vertices.size();
    if (vCount > 0) {
        // Sample vertices for speed on massive meshes while retaining silhouette precision
        size_t step = (vCount > 10000) ? (vCount / 5000) : 1;
        for (size_t i = 0; i < vCount; i += step) {
            const auto& v = mesh.vertices[i];
            if (!std::isfinite(v.pos.x) || !std::isfinite(v.pos.y) || !std::isfinite(v.pos.z)) continue;
            XMVECTOR p = XMLoadFloat3(&v.pos);
            XMVECTOR pv = XMVector3Transform(p, wv);
            XMFLOAT3 pt;
            XMStoreFloat3(&pt, pv);
            minX = (std::min)(minX, pt.x);
            maxX = (std::max)(maxX, pt.x);
            minY = (std::min)(minY, pt.y);
            maxY = (std::max)(maxY, pt.y);
            minZ = (std::min)(minZ, pt.z);
            maxZ = (std::max)(maxZ, pt.z);
        }
    }

    // Safety fallback: if vertices were empty or degenerate, project the 8 bounding box corners
    if (minX >= maxX || minY >= maxY || !std::isfinite(minX) || !std::isfinite(maxX)) {
        float hx = (bMax.x - bMin.x) * 0.5f;
        float hy = (bMax.y - bMin.y) * 0.5f;
        float hz = (bMax.z - bMin.z) * 0.5f;
        if (hx <= 0.0001f || !std::isfinite(hx)) hx = 0.5f;
        if (hy <= 0.0001f || !std::isfinite(hy)) hy = 0.5f;
        if (hz <= 0.0001f || !std::isfinite(hz)) hz = 0.5f;

        XMFLOAT3 corners[8] = {{-hx, -hy, -hz}, {hx, -hy, -hz}, {-hx, hy, -hz}, {hx, hy, -hz},
                               {-hx, -hy, hz},  {hx, -hy, hz},  {-hx, hy, hz},  {hx, hy, hz}};
        minX = 1e9f;
        maxX = -1e9f;
        minY = 1e9f;
        maxY = -1e9f;
        minZ = 1e9f;
        maxZ = -1e9f;
        for (int i = 0; i < 8; ++i) {
            XMVECTOR cVec = XMLoadFloat3(&corners[i]);
            XMVECTOR pv = XMVector3Transform(cVec, view);
            XMFLOAT3 pt;
            XMStoreFloat3(&pt, pv);
            minX = (std::min)(minX, pt.x);
            maxX = (std::max)(maxX, pt.x);
            minY = (std::min)(minY, pt.y);
            maxY = (std::max)(maxY, pt.y);
            minZ = (std::min)(minZ, pt.z);
            maxZ = (std::max)(maxZ, pt.z);
        }
    }

    // True screen-space visual center
    float midX = (minX + maxX) * 0.5f;
    float midY = (minY + maxY) * 0.5f;
    float extentX = (std::max)(maxX - minX, 1e-4f);
    float extentY = (std::max)(maxY - minY, 1e-4f);
    float extentZ = (std::max)(maxZ - minZ, 1e-4f);

    // Center model in view space
    XMMATRIX centerOffset = XMMatrixTranslation(-midX, -midY, 0.0f);
    view = view * centerOffset;

    // Framing: 6% margin padding on each side (model fills 88% of screen), preserving aspect ratio
    float fillRatio = 0.88f;
    float targetW = extentX / fillRatio;
    float targetH = extentY / fillRatio;
    float aspect = (height > 0) ? ((float)width / (float)height) : 1.0f;
    float viewW, viewH;
    if (targetW / aspect > targetH) {
        viewW = targetW;
        viewH = targetW / aspect;
    } else {
        viewH = targetH;
        viewW = targetH * aspect;
    }

    float depthPadding = (std::max)(extentZ * 0.5f, 50.0f);
    float nearZ = minZ - depthPadding;
    float farZ = maxZ + depthPadding;
    if (nearZ >= farZ - 1.0f) {
        nearZ = -1000.0f;
        farZ = 1000.0f;
    }

    XMMATRIX proj = XMMatrixOrthographicLH(viewW, viewH, nearZ, farZ);
    XMMATRIX wvp = world * view * proj;

    ConstantBufferData cb{};
    cb.worldViewProj = wvp;
    cb.world = world;
    cb.lightDir = XMFLOAT4(0.40f, 0.75f, 0.45f, 0.0f);
    cb.cameraPos = XMFLOAT4(dirX * camDist, dirY * camDist, dirZ * camDist, 1.0f);
    cb.baseColor = XMFLOAT4(0.80f, 0.84f, 0.89f, 1.0f); // Sleek titanium ceramic clay

    context->UpdateSubresource(s_meshCB, 0, nullptr, &cb, 0, 0);

    D3D11_VIEWPORT vp{};
    vp.Width = (float)width;
    vp.Height = (float)height;
    vp.MinDepth = 0.0f;
    vp.MaxDepth = 1.0f;
    context->RSSetViewports(1, &vp);
    context->RSSetState(s_meshRS);
    context->OMSetDepthStencilState(s_meshDSS, 0);

    // Transparent background for seamless Explorer thumbnail integration
    float clearColor[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    context->ClearRenderTargetView(rtv, clearColor);
    context->ClearDepthStencilView(dsv, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);
    context->OMSetRenderTargets(1, &rtv, dsv);

    context->IASetInputLayout(s_meshLayout);
    UINT stride = sizeof(Vertex3D), offset = 0;
    context->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
    context->IASetIndexBuffer(ib, DXGI_FORMAT_R32_UINT, 0);
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    context->VSSetShader(s_meshVS, nullptr, 0);
    context->VSSetConstantBuffers(0, 1, &s_meshCB);
    context->PSSetShader(s_meshPS, nullptr, 0);
    context->PSSetConstantBuffers(0, 1, &s_meshCB);

    context->DrawIndexed((UINT)mesh.indices.size(), 0, 0);

    // Resolve MSAA if enabled
    if (sampleCount > 1 && resolveTexture) {
        context->ResolveSubresource(resolveTexture, 0, rtTexture, 0, DXGI_FORMAT_B8G8R8A8_UNORM);
        context->CopyResource(stagingTexture, resolveTexture);
    } else {
        context->CopyResource(stagingTexture, rtTexture);
    }

    D3D11_MAPPED_SUBRESOURCE mapped{};
    hr = context->Map(stagingTexture, 0, D3D11_MAP_READ, 0, &mapped);
    if (FAILED(hr)) {
        if (vb) vb->Release();
        if (ib) ib->Release();
        if (rtv) rtv->Release();
        if (dsv) dsv->Release();
        if (rtTexture) rtTexture->Release();
        if (depthTexture) depthTexture->Release();
        if (resolveTexture) resolveTexture->Release();
        if (stagingTexture) stagingTexture->Release();
        return hr;
    }

    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = (LONG)width;
    bi.bmiHeader.biHeight = -(LONG)height; // top-down
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HDC screenDC = GetDC(nullptr);
    HBITMAP hBmp = CreateDIBSection(screenDC, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screenDC);

    if (hBmp && bits) {
        for (UINT y = 0; y < height; ++y) {
            memcpy((BYTE*)bits + (size_t)y * width * 4, (const BYTE*)mapped.pData + (size_t)y * mapped.RowPitch,
                   width * 4);
        }
        *outBitmap = hBmp;
    }

    context->Unmap(stagingTexture, 0);

    if (vb) vb->Release();
    if (ib) ib->Release();
    if (rtv) rtv->Release();
    if (dsv) dsv->Release();
    if (rtTexture) rtTexture->Release();
    if (depthTexture) depthTexture->Release();
    if (resolveTexture) resolveTexture->Release();
    if (stagingTexture) stagingTexture->Release();

    return *outBitmap ? S_OK : E_FAIL;
}

static const wchar_t* MODEL3D_PREVIEW_WINDOW_CLASS = L"ShellThumbsModel3DPreviewWindowClass";

struct Model3DPreviewState {
    MeshData mesh;
    float yaw{XMConvertToRadians(35.0f)};
    float pitch{XMConvertToRadians(28.0f)};
    float zoom{1.0f};
    float panX{0.0f};
    float panY{0.0f};

    XMFLOAT3 bMin{1e9f, 1e9f, 1e9f};
    XMFLOAT3 bMax{-1e9f, -1e9f, -1e9f};
    XMFLOAT3 center{0.0f, 0.0f, 0.0f};
    float maxDim{1.0f};

    bool isOrbiting{false};
    bool isPanning{false};
    POINT lastMousePos{0, 0};

    ID3D11Buffer* vb{nullptr};
    ID3D11Buffer* ib{nullptr};
    ID3D11Texture2D* rtTexture{nullptr};
    ID3D11RenderTargetView* rtv{nullptr};
    ID3D11Texture2D* depthTexture{nullptr};
    ID3D11DepthStencilView* dsv{nullptr};
    ID3D11Texture2D* resolveTexture{nullptr};
    ID3D11Texture2D* stagingTexture{nullptr};
    UINT rtW{0};
    UINT rtH{0};

    HBITMAP hDIB{nullptr};
    void* dibBits{nullptr};
    UINT dibW{0};
    UINT dibH{0};

    HFONT hudFont{nullptr};

    ~Model3DPreviewState() {
        if (vb) {
            vb->Release();
            vb = nullptr;
        }
        if (ib) {
            ib->Release();
            ib = nullptr;
        }
        ReleaseRenderTargets();
        if (hDIB) {
            DeleteObject(hDIB);
            hDIB = nullptr;
            dibBits = nullptr;
        }
        if (hudFont) {
            DeleteObject(hudFont);
            hudFont = nullptr;
        }
    }

    void ReleaseRenderTargets() {
        if (rtv) {
            rtv->Release();
            rtv = nullptr;
        }
        if (dsv) {
            dsv->Release();
            dsv = nullptr;
        }
        if (rtTexture) {
            rtTexture->Release();
            rtTexture = nullptr;
        }
        if (depthTexture) {
            depthTexture->Release();
            depthTexture = nullptr;
        }
        if (resolveTexture) {
            resolveTexture->Release();
            resolveTexture = nullptr;
        }
        if (stagingTexture) {
            stagingTexture->Release();
            stagingTexture = nullptr;
        }
        rtW = 0;
        rtH = 0;
    }
};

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

static void RenderModel3DPreviewFrame(HWND hwnd, Model3DPreviewState* state, HDC targetDc) {
    if (!state || state->mesh.vertices.empty() || state->mesh.indices.empty()) return;

    RECT rc{};
    GetClientRect(hwnd, &rc);
    UINT width = (UINT)(std::max)(1L, rc.right - rc.left);
    UINT height = (UINT)(std::max)(1L, rc.bottom - rc.top);

    std::lock_guard<std::mutex> lock(g_d3dMutex);
    if (!EnsureD3DPipeline()) return;

    if (!state->vb) {
        D3D11_BUFFER_DESC vbd{};
        vbd.Usage = D3D11_USAGE_DEFAULT;
        vbd.ByteWidth = (UINT)(state->mesh.vertices.size() * sizeof(Vertex3D));
        vbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        D3D11_SUBRESOURCE_DATA vInitData{state->mesh.vertices.data(), 0, 0};
        s_d3dDevice->CreateBuffer(&vbd, &vInitData, &state->vb);
    }
    if (!state->ib) {
        D3D11_BUFFER_DESC ibd{};
        ibd.Usage = D3D11_USAGE_DEFAULT;
        ibd.ByteWidth = (UINT)(state->mesh.indices.size() * sizeof(uint32_t));
        ibd.BindFlags = D3D11_BIND_INDEX_BUFFER;
        D3D11_SUBRESOURCE_DATA iInitData{state->mesh.indices.data(), 0, 0};
        s_d3dDevice->CreateBuffer(&ibd, &iInitData, &state->ib);
    }
    if (!state->vb || !state->ib) return;

    if (state->rtW != width || state->rtH != height || !state->rtTexture) {
        state->ReleaseRenderTargets();

        D3D11_TEXTURE2D_DESC td{};
        td.Width = width;
        td.Height = height;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        td.SampleDesc.Count = s_sampleCount;
        td.SampleDesc.Quality = s_msaaQuality;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_RENDER_TARGET;
        s_d3dDevice->CreateTexture2D(&td, nullptr, &state->rtTexture);
        if (state->rtTexture) {
            s_d3dDevice->CreateRenderTargetView(state->rtTexture, nullptr, &state->rtv);
        }

        D3D11_TEXTURE2D_DESC dtd = td;
        dtd.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
        dtd.BindFlags = D3D11_BIND_DEPTH_STENCIL;
        s_d3dDevice->CreateTexture2D(&dtd, nullptr, &state->depthTexture);
        if (state->depthTexture) {
            s_d3dDevice->CreateDepthStencilView(state->depthTexture, nullptr, &state->dsv);
        }

        if (s_sampleCount > 1) {
            D3D11_TEXTURE2D_DESC rtd = td;
            rtd.SampleDesc.Count = 1;
            rtd.SampleDesc.Quality = 0;
            s_d3dDevice->CreateTexture2D(&rtd, nullptr, &state->resolveTexture);
        }

        D3D11_TEXTURE2D_DESC std_desc = td;
        std_desc.SampleDesc.Count = 1;
        std_desc.SampleDesc.Quality = 0;
        std_desc.Usage = D3D11_USAGE_STAGING;
        std_desc.BindFlags = 0;
        std_desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        s_d3dDevice->CreateTexture2D(&std_desc, nullptr, &state->stagingTexture);

        state->rtW = width;
        state->rtH = height;
    }

    if (!state->rtv || !state->dsv || !state->stagingTexture) return;

    if (state->dibW != width || state->dibH != height || !state->hDIB) {
        if (state->hDIB) {
            DeleteObject(state->hDIB);
            state->hDIB = nullptr;
            state->dibBits = nullptr;
        }
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = (LONG)width;
        bi.bmiHeader.biHeight = -(LONG)height; // top-down
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        HDC screenDC = GetDC(nullptr);
        state->hDIB = CreateDIBSection(screenDC, &bi, DIB_RGB_COLORS, &state->dibBits, nullptr, 0);
        ReleaseDC(nullptr, screenDC);
        state->dibW = width;
        state->dibH = height;
    }
    if (!state->hDIB || !state->dibBits) return;

    // View matrix from yaw/pitch
    float dirX = cosf(state->pitch) * sinf(state->yaw);
    float dirY = sinf(state->pitch);
    float dirZ = cosf(state->pitch) * cosf(state->yaw);

    float camDist = (std::max)(state->maxDim * 3.0f, 100.0f);
    XMVECTOR eye = XMVectorSet(dirX * camDist, dirY * camDist, dirZ * camDist, 1.0f);
    XMVECTOR target = XMVectorZero();
    XMVECTOR up = XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
    XMMATRIX view = XMMatrixLookAtLH(eye, target, up);

    XMMATRIX world = XMMatrixTranslation(-state->center.x, -state->center.y, -state->center.z);

    // Compute view dimension and orthographic projection
    float aspect = (float)width / (float)height;
    float baseViewDim = state->maxDim * 1.15f;
    float viewW, viewH;
    if (aspect >= 1.0f) {
        viewH = baseViewDim / state->zoom;
        viewW = viewH * aspect;
    } else {
        viewW = baseViewDim / state->zoom;
        viewH = viewW / aspect;
    }

    float nearZ = 0.5f;
    float farZ = camDist + (std::max)(state->maxDim * 5.0f, 500.0f);
    XMMATRIX proj = XMMatrixOrthographicLH(viewW, viewH, nearZ, farZ);
    XMMATRIX panM = XMMatrixTranslation(state->panX, state->panY, 0.0f);
    XMMATRIX wvp = world * view * panM * proj;

    // Camera-relative key light (orbits with camera)
    float lightYaw = state->yaw + XMConvertToRadians(25.0f);
    float lightPitch = state->pitch + XMConvertToRadians(30.0f);
    XMVECTOR lDir =
        XMVectorSet(cosf(lightPitch) * sinf(lightYaw), sinf(lightPitch), cosf(lightPitch) * cosf(lightYaw), 0.0f);

    ConstantBufferData cb{};
    cb.worldViewProj = wvp;
    cb.world = world;
    XMStoreFloat4(&cb.lightDir, lDir);
    cb.cameraPos = XMFLOAT4(dirX * camDist, dirY * camDist, dirZ * camDist, 1.0f);
    cb.baseColor = XMFLOAT4(0.80f, 0.84f, 0.89f, 1.0f);
    s_d3dContext->UpdateSubresource(s_meshCB, 0, nullptr, &cb, 0, 0);

    D3D11_VIEWPORT vp{};
    vp.Width = (float)width;
    vp.Height = (float)height;
    vp.MinDepth = 0.0f;
    vp.MaxDepth = 1.0f;
    s_d3dContext->RSSetViewports(1, &vp);
    s_d3dContext->RSSetState(s_meshRS);
    s_d3dContext->OMSetDepthStencilState(s_meshDSS, 0);

    bool dark = IsHostDarkMode();
    float bgVal = dark ? (32.0f / 255.0f) : (243.0f / 255.0f);
    float clearColor[4] = {bgVal, bgVal, bgVal, 1.0f};
    s_d3dContext->ClearRenderTargetView(state->rtv, clearColor);
    s_d3dContext->ClearDepthStencilView(state->dsv, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);
    s_d3dContext->OMSetRenderTargets(1, &state->rtv, state->dsv);

    s_d3dContext->IASetInputLayout(s_meshLayout);
    UINT stride = sizeof(Vertex3D), offset = 0;
    s_d3dContext->IASetVertexBuffers(0, 1, &state->vb, &stride, &offset);
    s_d3dContext->IASetIndexBuffer(state->ib, DXGI_FORMAT_R32_UINT, 0);
    s_d3dContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    s_d3dContext->VSSetShader(s_meshVS, nullptr, 0);
    s_d3dContext->VSSetConstantBuffers(0, 1, &s_meshCB);
    s_d3dContext->PSSetShader(s_meshPS, nullptr, 0);
    s_d3dContext->PSSetConstantBuffers(0, 1, &s_meshCB);

    s_d3dContext->DrawIndexed((UINT)state->mesh.indices.size(), 0, 0);

    if (s_sampleCount > 1 && state->resolveTexture) {
        s_d3dContext->ResolveSubresource(state->resolveTexture, 0, state->rtTexture, 0, DXGI_FORMAT_B8G8R8A8_UNORM);
        s_d3dContext->CopyResource(state->stagingTexture, state->resolveTexture);
    } else {
        s_d3dContext->CopyResource(state->stagingTexture, state->rtTexture);
    }

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (SUCCEEDED(s_d3dContext->Map(state->stagingTexture, 0, D3D11_MAP_READ, 0, &mapped))) {
        for (UINT y = 0; y < height; ++y) {
            memcpy((BYTE*)state->dibBits + (size_t)y * width * 4,
                   (const BYTE*)mapped.pData + (size_t)y * mapped.RowPitch, width * 4);
        }
        s_d3dContext->Unmap(state->stagingTexture, 0);
    }

    HDC memDC = CreateCompatibleDC(targetDc);
    HGDIOBJ oldBmp = SelectObject(memDC, state->hDIB);

    // Subtle modern Fluent HUD overlay at bottom
    if (width > 220 && height > 100) {
        if (!state->hudFont) {
            state->hudFont =
                CreateFontW(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                            CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
        }
        HGDIOBJ oldFont = SelectObject(memDC, state->hudFont);
        const wchar_t* hudText = L"Orbit: Drag  \x2022  Pan: Right-Drag  \x2022  Zoom: Wheel  \x2022  Reset: 2x Click";
        SIZE textSize{};
        GetTextExtentPoint32W(memDC, hudText, (int)wcslen(hudText), &textSize);

        int pillW = textSize.cx + 24;
        int pillH = textSize.cy + 10;
        int pillX = (int)(width - pillW) / 2;
        int pillY = (int)height - pillH - 12;

        HBRUSH bgPillBrush = CreateSolidBrush(dark ? RGB(28, 28, 28) : RGB(255, 255, 255));
        HPEN borderPen = CreatePen(PS_SOLID, 1, dark ? RGB(58, 58, 58) : RGB(218, 218, 218));
        HGDIOBJ oldBrush = SelectObject(memDC, bgPillBrush);
        HGDIOBJ oldPen = SelectObject(memDC, borderPen);

        RoundRect(memDC, pillX, pillY, pillX + pillW, pillY + pillH, 12, 12);

        SelectObject(memDC, oldBrush);
        SelectObject(memDC, oldPen);
        DeleteObject(bgPillBrush);
        DeleteObject(borderPen);

        SetBkMode(memDC, TRANSPARENT);
        SetTextColor(memDC, dark ? RGB(200, 200, 200) : RGB(60, 60, 60));
        RECT textRc{pillX, pillY, pillX + pillW, pillY + pillH};
        DrawTextW(memDC, hudText, -1, &textRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

        SelectObject(memDC, oldFont);
    }

    BitBlt(targetDc, 0, 0, width, height, memDC, 0, 0, SRCCOPY);
    SelectObject(memDC, oldBmp);
    DeleteDC(memDC);
}

static LRESULT CALLBACK Model3DPreviewWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    Model3DPreviewState* state = (Model3DPreviewState*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);

    switch (msg) {
    case WM_CREATE: {
        CREATESTRUCTW* cs = (CREATESTRUCTW*)lp;
        state = (Model3DPreviewState*)cs->lpCreateParams;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)state);
        return 0;
    }

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RenderModel3DPreviewFrame(hwnd, state, hdc);
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_PRINT:
    case WM_PRINTCLIENT: {
        RenderModel3DPreviewFrame(hwnd, state, (HDC)wp);
        return 0;
    }

    case WM_SIZE: {
        if (state) {
            state->ReleaseRenderTargets();
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }

    case WM_SETCURSOR: {
        if (LOWORD(lp) == HTCLIENT && state) {
            if (state->isOrbiting || state->isPanning) {
                SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
            } else {
                SetCursor(LoadCursorW(nullptr, IDC_ARROW));
            }
            return TRUE;
        }
        break;
    }

    case WM_MOUSEACTIVATE:
        return MA_ACTIVATE;

    case WM_LBUTTONDOWN: {
        if (!state) return 0;
        SetFocus(hwnd);
        SetCapture(hwnd);
        state->isOrbiting = true;
        state->lastMousePos = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
        return 0;
    }

    case WM_RBUTTONDOWN:
    case WM_MBUTTONDOWN: {
        if (!state) return 0;
        SetFocus(hwnd);
        SetCapture(hwnd);
        state->isPanning = true;
        state->lastMousePos = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
        return 0;
    }

    case WM_MOUSEMOVE: {
        if (!state) return 0;
        int x = GET_X_LPARAM(lp);
        int y = GET_Y_LPARAM(lp);
        int dx = x - state->lastMousePos.x;
        int dy = y - state->lastMousePos.y;

        if (state->isOrbiting) {
            if (wp & MK_SHIFT) {
                RECT rc{};
                GetClientRect(hwnd, &rc);
                float viewScale = (state->maxDim * 1.15f / state->zoom) / (float)(std::max)(1L, rc.bottom - rc.top);
                state->panX += dx * viewScale;
                state->panY -= dy * viewScale;
            } else {
                state->yaw += dx * 0.008f;
                state->pitch += dy * 0.008f;
                state->pitch = (std::clamp)(state->pitch, -XM_PIDIV2 + 0.05f, XM_PIDIV2 - 0.05f);
            }
            state->lastMousePos = {x, y};
            InvalidateRect(hwnd, nullptr, FALSE);
        } else if (state->isPanning) {
            RECT rc{};
            GetClientRect(hwnd, &rc);
            float viewScale = (state->maxDim * 1.15f / state->zoom) / (float)(std::max)(1L, rc.bottom - rc.top);
            state->panX += dx * viewScale;
            state->panY -= dy * viewScale;
            state->lastMousePos = {x, y};
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }

    case WM_LBUTTONUP: {
        if (state && state->isOrbiting) {
            state->isOrbiting = false;
            ReleaseCapture();
            SetCursor(LoadCursorW(nullptr, IDC_ARROW));
        }
        return 0;
    }

    case WM_RBUTTONUP:
    case WM_MBUTTONUP: {
        if (state && state->isPanning) {
            state->isPanning = false;
            ReleaseCapture();
            SetCursor(LoadCursorW(nullptr, IDC_ARROW));
        }
        return 0;
    }

    case WM_MOUSEWHEEL: {
        if (!state) return 0;
        int delta = GET_WHEEL_DELTA_WPARAM(wp);
        float factor = (delta > 0) ? 1.12f : 0.89f;
        state->zoom *= factor;
        state->zoom = (std::clamp)(state->zoom, 0.05f, 50.0f);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }

    case WM_LBUTTONDBLCLK: {
        if (!state) return 0;
        state->yaw = XMConvertToRadians(35.0f);
        state->pitch = XMConvertToRadians(28.0f);
        state->zoom = 1.0f;
        state->panX = 0.0f;
        state->panY = 0.0f;
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }

    case WM_KEYDOWN: {
        if (!state) return 0;
        if (wp == 'R' || wp == VK_HOME) {
            state->yaw = XMConvertToRadians(35.0f);
            state->pitch = XMConvertToRadians(28.0f);
            state->zoom = 1.0f;
            state->panX = 0.0f;
            state->panY = 0.0f;
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        break;
    }

    case WM_DESTROY: {
        if (state) {
            delete state;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        }
        return 0;
    }
    }

    return DefWindowProcW(hwnd, msg, wp, lp);
}

HRESULT RenderMeshDataToWindow(const MeshData& mesh, HWND hwnd) {
    if (!IsWindow(hwnd) || mesh.vertices.empty() || mesh.indices.empty()) return E_INVALIDARG;

    HWND existingChild = GetWindow(hwnd, GW_CHILD);
    if (existingChild) {
        DestroyWindow(existingChild);
    }

    HINSTANCE hInst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{sizeof(wc)};
    if (!GetClassInfoExW(hInst, MODEL3D_PREVIEW_WINDOW_CLASS, &wc)) {
        wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
        wc.lpfnWndProc = Model3DPreviewWndProc;
        wc.hInstance = hInst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = MODEL3D_PREVIEW_WINDOW_CLASS;
        RegisterClassExW(&wc);
    }

    RECT rc{};
    GetClientRect(hwnd, &rc);
    int width = rc.right - rc.left;
    int height = rc.bottom - rc.top;
    if (width <= 0) width = 100;
    if (height <= 0) height = 100;

    auto state = std::make_unique<Model3DPreviewState>();
    state->mesh = mesh;

    XMFLOAT3 bMin = mesh.bMin;
    XMFLOAT3 bMax = mesh.bMax;
    if ((bMin.x > bMax.x || (bMax.x - bMin.x) < 1e-4f || !std::isfinite(bMin.x) || !std::isfinite(bMax.x)) &&
        !mesh.vertices.empty()) {
        bMin = {1e9f, 1e9f, 1e9f};
        bMax = {-1e9f, -1e9f, -1e9f};
        for (const auto& v : mesh.vertices) {
            if (std::isfinite(v.pos.x) && std::isfinite(v.pos.y) && std::isfinite(v.pos.z)) {
                bMin.x = (std::min)(bMin.x, v.pos.x);
                bMax.x = (std::max)(bMax.x, v.pos.x);
                bMin.y = (std::min)(bMin.y, v.pos.y);
                bMax.y = (std::max)(bMax.y, v.pos.y);
                bMin.z = (std::min)(bMin.z, v.pos.z);
                bMax.z = (std::max)(bMax.z, v.pos.z);
            }
        }
    }

    if (!std::isfinite(bMin.x) || !std::isfinite(bMin.y) || !std::isfinite(bMin.z) || !std::isfinite(bMax.x) ||
        !std::isfinite(bMax.y) || !std::isfinite(bMax.z) || bMin.x >= bMax.x) {
        bMin = {-1.0f, -1.0f, -1.0f};
        bMax = {1.0f, 1.0f, 1.0f};
    }

    state->bMin = bMin;
    state->bMax = bMax;
    state->center = XMFLOAT3((bMin.x + bMax.x) * 0.5f, (bMin.y + bMax.y) * 0.5f, (bMin.z + bMax.z) * 0.5f);
    float extentX = bMax.x - bMin.x;
    float extentY = bMax.y - bMin.y;
    float extentZ = bMax.z - bMin.z;
    float boundingSphereDiam = sqrtf(extentX * extentX + extentY * extentY + extentZ * extentZ);
    state->maxDim = (std::max)({extentX, extentY, extentZ, boundingSphereDiam * 0.75f});
    if (state->maxDim < 1e-4f || !std::isfinite(state->maxDim)) state->maxDim = 1.0f;

    HWND child =
        CreateWindowExW(0, MODEL3D_PREVIEW_WINDOW_CLASS, L"", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
                        0, 0, width, height, hwnd, nullptr, hInst, state.get());

    if (!child) return HRESULT_FROM_WIN32(GetLastError());

    state.release();
    return S_OK;
}

namespace {

static HRESULT RenderMeshToBitmapInternal(const MeshData& mesh, UINT width, UINT height, HBITMAP* outBitmap) {
    return RenderMeshDataToBitmap(mesh, width, height, outBitmap);
}

static HRESULT RenderMeshToWindowInternal(const MeshData& mesh, HWND hwnd) {
    return RenderMeshDataToWindow(mesh, hwnd);
}

// ─────────────────────────────────────────────────────────────────────────────
// GLB (glTF 2.0 Binary) Parser
// ─────────────────────────────────────────────────────────────────────────────

struct GlbAccessor {
    int bufferView{-1};
    size_t byteOffset{0};
    int componentType{0};
    size_t count{0};
    std::string type;
};

struct GlbBufferView {
    size_t byteOffset{0};
    size_t byteLength{0};
    size_t byteStride{0};
};

struct GlbPrimitive {
    int meshIndex{-1};
    int posAccessor{-1};
    int normAccessor{-1};
    int indicesAccessor{-1};
};

static size_t SkipGlbWs(const std::string& s, size_t pos) {
    while (pos < s.size() && (s[pos] == ' ' || s[pos] == '\t' || s[pos] == '\n' || s[pos] == '\r'))
        pos++;
    return pos;
}

static std::string ExtractGlbString(const std::string& s, size_t& pos) {
    std::string res;
    if (pos >= s.size() || s[pos] != '"') return res;
    pos++;
    while (pos < s.size() && s[pos] != '"') {
        if (s[pos] == '\\' && pos + 1 < s.size()) pos++;
        res += s[pos++];
    }
    if (pos < s.size()) pos++;
    return res;
}

static long long ExtractGlbInt(const std::string& s, size_t& pos) {
    pos = SkipGlbWs(s, pos);
    char* endp = nullptr;
    long long val = strtoll(&s[pos], &endp, 10);
    pos = (size_t)(endp - s.data());
    return val;
}

static size_t FindMatchingGlb(const std::string& s, size_t start) {
    if (start >= s.size()) return std::string::npos;
    char openChar = s[start];
    char closeChar = (openChar == '{') ? '}' : (openChar == '[') ? ']' : '\0';
    if (!closeChar) return std::string::npos;
    int depth = 0;
    bool inString = false;
    for (size_t i = start; i < s.size(); ++i) {
        if (s[i] == '"' && (i == 0 || s[i - 1] != '\\')) {
            inString = !inString;
            continue;
        }
        if (inString) continue;
        if (s[i] == openChar)
            depth++;
        else if (s[i] == closeChar) {
            depth--;
            if (depth == 0) return i;
        }
    }
    return std::string::npos;
}

static std::vector<float> ExtractGlbFloatArray(const std::string& s, size_t pos) {
    std::vector<float> res;
    size_t start = s.find('[', pos);
    if (start == std::string::npos) return res;
    size_t end = s.find(']', start);
    if (end == std::string::npos) return res;
    size_t p = start + 1;
    while (p < end) {
        while (p < end && (s[p] == ' ' || s[p] == ',' || s[p] == '\t' || s[p] == '\n' || s[p] == '\r'))
            p++;
        if (p >= end) break;
        char* next = nullptr;
        float val = strtof(&s[p], &next);
        p = (size_t)(next - s.data());
        res.push_back(val);
    }
    return res;
}

static size_t FindTopLevelGlbKey(const std::string& json, const std::string& key) {
    int depth = 0;
    bool inString = false;
    std::string needle = "\"" + key + "\"";
    for (size_t i = 0; i < json.size(); ++i) {
        if (json[i] == '"' && (i == 0 || json[i - 1] != '\\')) {
            inString = !inString;
            if (inString && depth == 1) {
                if (json.compare(i, needle.size(), needle) == 0) {
                    return i;
                }
            }
            continue;
        }
        if (inString) continue;
        if (json[i] == '{' || json[i] == '[')
            depth++;
        else if (json[i] == '}' || json[i] == ']')
            depth--;
    }
    return std::string::npos;
}

static bool ParseGltfCommon(const std::string& json, const uint8_t* pBin, size_t binLen, MeshData& outMesh) {
    if (!pBin || binLen == 0) return false;

    // 1. bufferViews
    std::vector<GlbBufferView> bufferViews;
    size_t bvPos = FindTopLevelGlbKey(json, "bufferViews");
    if (bvPos != std::string::npos) {
        size_t arrStart = json.find('[', bvPos);
        if (arrStart != std::string::npos) {
            size_t arrEnd = FindMatchingGlb(json, arrStart);
            size_t cur = arrStart + 1;
            while (cur < arrEnd) {
                size_t objStart = json.find('{', cur);
                if (objStart >= arrEnd) break;
                size_t objEnd = FindMatchingGlb(json, objStart);
                std::string objStr = json.substr(objStart, objEnd - objStart + 1);

                GlbBufferView bv;
                size_t p = objStr.find("\"byteLength\":");
                if (p != std::string::npos) {
                    p += 13;
                    bv.byteLength = (size_t)ExtractGlbInt(objStr, p);
                }
                p = objStr.find("\"byteOffset\":");
                if (p != std::string::npos) {
                    p += 13;
                    bv.byteOffset = (size_t)ExtractGlbInt(objStr, p);
                }
                p = objStr.find("\"byteStride\":");
                if (p != std::string::npos) {
                    p += 13;
                    bv.byteStride = (size_t)ExtractGlbInt(objStr, p);
                }

                bufferViews.push_back(bv);
                cur = objEnd + 1;
            }
        }
    }

    // 2. accessors
    std::vector<GlbAccessor> accessors;
    size_t accPos = FindTopLevelGlbKey(json, "accessors");
    if (accPos != std::string::npos) {
        size_t arrStart = json.find('[', accPos);
        if (arrStart != std::string::npos) {
            size_t arrEnd = FindMatchingGlb(json, arrStart);
            size_t cur = arrStart + 1;
            while (cur < arrEnd) {
                size_t objStart = json.find('{', cur);
                if (objStart >= arrEnd) break;
                size_t objEnd = FindMatchingGlb(json, objStart);
                std::string objStr = json.substr(objStart, objEnd - objStart + 1);

                GlbAccessor acc;
                size_t p = objStr.find("\"bufferView\":");
                if (p != std::string::npos) {
                    p += 13;
                    acc.bufferView = (int)ExtractGlbInt(objStr, p);
                }
                p = objStr.find("\"byteOffset\":");
                if (p != std::string::npos) {
                    p += 13;
                    acc.byteOffset = (size_t)ExtractGlbInt(objStr, p);
                }
                p = objStr.find("\"componentType\":");
                if (p != std::string::npos) {
                    p += 16;
                    acc.componentType = (int)ExtractGlbInt(objStr, p);
                }
                p = objStr.find("\"count\":");
                if (p != std::string::npos) {
                    p += 8;
                    acc.count = (size_t)ExtractGlbInt(objStr, p);
                }
                p = objStr.find("\"type\":");
                if (p != std::string::npos) {
                    p += 7;
                    p = SkipGlbWs(objStr, p);
                    acc.type = ExtractGlbString(objStr, p);
                }

                accessors.push_back(acc);
                cur = objEnd + 1;
            }
        }
    }

    // 3. nodes & transforms
    struct GlbNode {
        int mesh{-1};
        XMMATRIX localMat{XMMatrixIdentity()};
        std::vector<int> children;
    };
    std::vector<GlbNode> glbNodes;
    std::unordered_set<int> childNodeIndices;

    size_t nodesPos = FindTopLevelGlbKey(json, "nodes");
    if (nodesPos != std::string::npos) {
        size_t arrStart = json.find('[', nodesPos);
        if (arrStart != std::string::npos) {
            size_t arrEnd = FindMatchingGlb(json, arrStart);
            size_t cur = arrStart + 1;
            while (cur < arrEnd) {
                size_t objStart = json.find('{', cur);
                if (objStart >= arrEnd) break;
                size_t objEnd = FindMatchingGlb(json, objStart);
                std::string objStr = json.substr(objStart, objEnd - objStart + 1);

                GlbNode node;
                size_t mPos = objStr.find("\"mesh\":");
                if (mPos != std::string::npos) {
                    mPos += 7;
                    node.mesh = (int)ExtractGlbInt(objStr, mPos);
                }

                // Check matrix first (16 floats)
                size_t matPos = objStr.find("\"matrix\":");
                if (matPos != std::string::npos) {
                    auto vals = ExtractGlbFloatArray(objStr, matPos);
                    if (vals.size() >= 16) {
                        node.localMat =
                            XMMATRIX(vals[0], vals[1], vals[2], vals[3], vals[4], vals[5], vals[6], vals[7], vals[8],
                                     vals[9], vals[10], vals[11], vals[12], vals[13], vals[14], vals[15]);
                    }
                } else {
                    float tx = 0, ty = 0, tz = 0;
                    size_t tPos = objStr.find("\"translation\":");
                    if (tPos != std::string::npos) {
                        auto vals = ExtractGlbFloatArray(objStr, tPos);
                        if (vals.size() >= 3) {
                            tx = vals[0];
                            ty = vals[1];
                            tz = vals[2];
                        }
                    }

                    float rx = 0, ry = 0, rz = 0, rw = 1;
                    size_t rPos = objStr.find("\"rotation\":");
                    if (rPos != std::string::npos) {
                        auto vals = ExtractGlbFloatArray(objStr, rPos);
                        if (vals.size() >= 4) {
                            rx = vals[0];
                            ry = vals[1];
                            rz = vals[2];
                            rw = vals[3];
                        }
                    }

                    float sx = 1, sy = 1, sz = 1;
                    size_t sPos = objStr.find("\"scale\":");
                    if (sPos != std::string::npos) {
                        auto vals = ExtractGlbFloatArray(objStr, sPos);
                        if (vals.size() >= 3) {
                            sx = vals[0];
                            sy = vals[1];
                            sz = vals[2];
                        }
                    }

                    node.localMat = XMMatrixScaling(sx, sy, sz) *
                                    XMMatrixRotationQuaternion(XMVectorSet(rx, ry, rz, rw)) *
                                    XMMatrixTranslation(tx, ty, tz);
                }

                // Parse children
                size_t chPos = objStr.find("\"children\":");
                if (chPos != std::string::npos) {
                    size_t chStart = objStr.find('[', chPos);
                    if (chStart != std::string::npos) {
                        size_t chEnd = objStr.find(']', chStart);
                        if (chEnd != std::string::npos) {
                            std::string chList = objStr.substr(chStart + 1, chEnd - chStart - 1);
                            size_t p = 0;
                            while (p < chList.size()) {
                                while (p < chList.size() && (chList[p] == ' ' || chList[p] == ',' || chList[p] == '\t'))
                                    p++;
                                if (p >= chList.size()) break;
                                char* endp = nullptr;
                                long cid = strtol(&chList[p], &endp, 10);
                                if (endp == &chList[p]) break;
                                p = (size_t)(endp - &chList[0]);
                                node.children.push_back((int)cid);
                                childNodeIndices.insert((int)cid);
                            }
                        }
                    }
                }

                glbNodes.push_back(node);
                cur = objEnd + 1;
            }
        }
    }

    std::unordered_map<int, XMMATRIX> meshTransforms;
    auto traverse = [&](auto& self, int nodeIdx, XMMATRIX parentMat) -> void {
        if (nodeIdx < 0 || nodeIdx >= (int)glbNodes.size()) return;
        const auto& n = glbNodes[nodeIdx];
        XMMATRIX world = n.localMat * parentMat;
        if (n.mesh >= 0) {
            meshTransforms[n.mesh] = world;
        }
        for (int ch : n.children) {
            self(self, ch, world);
        }
    };

    for (int i = 0; i < (int)glbNodes.size(); ++i) {
        if (childNodeIndices.find(i) == childNodeIndices.end()) {
            traverse(traverse, i, XMMatrixIdentity());
        }
    }

    // 4. meshes & primitives
    std::vector<GlbPrimitive> primitives;
    size_t meshPos = FindTopLevelGlbKey(json, "meshes");
    if (meshPos != std::string::npos) {
        size_t arrStart = json.find('[', meshPos);
        if (arrStart != std::string::npos) {
            size_t arrEnd = FindMatchingGlb(json, arrStart);
            size_t cur = arrStart + 1;
            int meshIdx = 0;
            while (cur < arrEnd) {
                size_t objStart = json.find('{', cur);
                if (objStart >= arrEnd) break;
                size_t objEnd = FindMatchingGlb(json, objStart);
                std::string meshObj = json.substr(objStart, objEnd - objStart + 1);

                size_t primsPos = meshObj.find("\"primitives\"");
                if (primsPos != std::string::npos) {
                    size_t pStart = meshObj.find('[', primsPos);
                    if (pStart != std::string::npos) {
                        size_t pEnd = FindMatchingGlb(meshObj, pStart);
                        size_t pCur = pStart + 1;
                        while (pCur < pEnd) {
                            size_t pObjStart = meshObj.find('{', pCur);
                            if (pObjStart >= pEnd) break;
                            size_t pObjEnd = FindMatchingGlb(meshObj, pObjStart);
                            std::string primObj = meshObj.substr(pObjStart, pObjEnd - pObjStart + 1);

                            GlbPrimitive prim;
                            prim.meshIndex = meshIdx;

                            size_t posAttr = primObj.find("\"POSITION\":");
                            if (posAttr != std::string::npos) {
                                posAttr += 11;
                                prim.posAccessor = (int)ExtractGlbInt(primObj, posAttr);
                            }
                            size_t normAttr = primObj.find("\"NORMAL\":");
                            if (normAttr != std::string::npos) {
                                normAttr += 9;
                                prim.normAccessor = (int)ExtractGlbInt(primObj, normAttr);
                            }
                            size_t idxAttr = primObj.find("\"indices\":");
                            if (idxAttr != std::string::npos) {
                                idxAttr += 10;
                                prim.indicesAccessor = (int)ExtractGlbInt(primObj, idxAttr);
                            }

                            primitives.push_back(prim);
                            pCur = pObjEnd + 1;
                        }
                    }
                }
                meshIdx++;
                cur = objEnd + 1;
            }
        }
    }

    if (primitives.empty()) return false;

    bool hasAnyNormals = false;
    for (const auto& prim : primitives) {
        if (prim.posAccessor < 0 || (size_t)prim.posAccessor >= accessors.size()) continue;

        const auto& posAcc = accessors[prim.posAccessor];
        if (posAcc.bufferView < 0 || (size_t)posAcc.bufferView >= bufferViews.size()) continue;
        const auto& posBv = bufferViews[posAcc.bufferView];

        size_t baseVertex = outMesh.vertices.size();
        size_t posByteOffset = posBv.byteOffset + posAcc.byteOffset;
        size_t posStride = posBv.byteStride ? posBv.byteStride : (sizeof(float) * 3);
        if (posByteOffset + posAcc.count * posStride > binLen) continue;

        const uint8_t* pPosData = pBin + posByteOffset;
        const uint8_t* pNormData = nullptr;
        size_t normStride = sizeof(float) * 3;
        if (prim.normAccessor >= 0 && (size_t)prim.normAccessor < accessors.size()) {
            const auto& normAcc = accessors[prim.normAccessor];
            if (normAcc.bufferView >= 0 && (size_t)normAcc.bufferView < bufferViews.size()) {
                const auto& normBv = bufferViews[normAcc.bufferView];
                size_t normByteOffset = normBv.byteOffset + normAcc.byteOffset;
                normStride = normBv.byteStride ? normBv.byteStride : (sizeof(float) * 3);
                if (normByteOffset + normAcc.count * normStride <= binLen) {
                    pNormData = pBin + normByteOffset;
                    hasAnyNormals = true;
                }
            }
        }

        XMMATRIX xform = XMMatrixIdentity();
        auto it = meshTransforms.find(prim.meshIndex);
        if (it != meshTransforms.end()) xform = it->second;

        if (posAcc.count > 5'000'000U) continue;
        outMesh.vertices.reserve(outMesh.vertices.size() + posAcc.count);
        for (size_t v = 0; v < posAcc.count; ++v) {
            const float* pPos = (const float*)(pPosData + v * posStride);
            XMVECTOR p = XMVector3Transform(XMVectorSet(pPos[0], pPos[1], pPos[2], 1.0f), xform);
            Vertex3D vert{};
            XMStoreFloat3(&vert.pos, p);

            if (pNormData) {
                const float* pN = (const float*)(pNormData + v * normStride);
                XMVECTOR n =
                    XMVector3Normalize(XMVector3TransformNormal(XMVectorSet(pN[0], pN[1], pN[2], 0.0f), xform));
                XMStoreFloat3(&vert.normal, n);
            }

            if (vert.pos.x < outMesh.bMin.x) outMesh.bMin.x = vert.pos.x;
            if (vert.pos.x > outMesh.bMax.x) outMesh.bMax.x = vert.pos.x;
            if (vert.pos.y < outMesh.bMin.y) outMesh.bMin.y = vert.pos.y;
            if (vert.pos.y > outMesh.bMax.y) outMesh.bMax.y = vert.pos.y;
            if (vert.pos.z < outMesh.bMin.z) outMesh.bMin.z = vert.pos.z;
            if (vert.pos.z > outMesh.bMax.z) outMesh.bMax.z = vert.pos.z;

            outMesh.vertices.push_back(vert);
        }

        // Indices
        if (prim.indicesAccessor >= 0 && (size_t)prim.indicesAccessor < accessors.size()) {
            const auto& idxAcc = accessors[prim.indicesAccessor];
            if (idxAcc.bufferView >= 0 && (size_t)idxAcc.bufferView < bufferViews.size()) {
                const auto& idxBv = bufferViews[idxAcc.bufferView];
                size_t idxByteOffset = idxBv.byteOffset + idxAcc.byteOffset;
                if (idxByteOffset > binLen || idxAcc.count > 15'000'000U) continue;
                const uint8_t* pIdxData = pBin + idxByteOffset;

                outMesh.indices.reserve(outMesh.indices.size() + idxAcc.count);
                for (size_t j = 0; j < idxAcc.count; ++j) {
                    uint32_t idx = 0;
                    if (idxAcc.componentType == 5123) { // UNSIGNED_SHORT
                        if (idxByteOffset + (j + 1) * sizeof(uint16_t) <= binLen) {
                            idx = *(const uint16_t*)(pIdxData + j * sizeof(uint16_t));
                        }
                    } else if (idxAcc.componentType == 5125) { // UNSIGNED_INT
                        if (idxByteOffset + (j + 1) * sizeof(uint32_t) <= binLen) {
                            idx = *(const uint32_t*)(pIdxData + j * sizeof(uint32_t));
                        }
                    } else if (idxAcc.componentType == 5121) { // UNSIGNED_BYTE
                        if (idxByteOffset + (j + 1) * sizeof(uint8_t) <= binLen) {
                            idx = *(const uint8_t*)(pIdxData + j * sizeof(uint8_t));
                        }
                    }
                    if (idx < posAcc.count) {
                        outMesh.indices.push_back((uint32_t)(baseVertex + idx));
                    }
                }
            }
        } else {
            // Unindexed sequential triangles
            outMesh.indices.reserve(outMesh.indices.size() + posAcc.count);
            for (size_t j = 0; j < posAcc.count; ++j) {
                outMesh.indices.push_back((uint32_t)(baseVertex + j));
            }
        }
    }

    if (outMesh.vertices.empty() || outMesh.indices.empty()) return false;

    if (!hasAnyNormals) {
        GenerateMeshNormals(outMesh);
    }
    return true;
}

static bool ParseGlbBuffer(const uint8_t* raw, size_t fsize, MeshData& outMesh) {
    if (!raw || fsize < 20) return false;
    uint32_t magic = *(const uint32_t*)&raw[0];
    uint32_t version = *(const uint32_t*)&raw[4];
    if (magic != 0x46546C67 || version != 2) return false;

    uint32_t jsonLen = *(const uint32_t*)&raw[12];
    uint32_t jsonType = *(const uint32_t*)&raw[16];
    if (jsonType != 0x4E4F534A || 20 + jsonLen > fsize) return false;

    std::string json((const char*)&raw[20], jsonLen);
    size_t binHeaderPos = 20 + jsonLen;
    if (binHeaderPos + 8 > fsize) return false;

    uint32_t binLen = *(const uint32_t*)&raw[binHeaderPos];
    const uint8_t* pBin = &raw[binHeaderPos + 8];
    size_t actualBinLen = fsize - (binHeaderPos + 8);
    if (binLen > actualBinLen) binLen = (uint32_t)actualBinLen;

    return ParseGltfCommon(json, pBin, binLen, outMesh);
}

static bool LoadGltfFile(LPCWSTR filePath, MeshData& outMesh) {
    if (!filePath || !*filePath) return false;
    HANDLE hFile =
        CreateFileW(filePath, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return false;

    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(hFile, &sz) || sz.QuadPart == 0 || sz.QuadPart > 50 * 1024 * 1024) {
        CloseHandle(hFile);
        return false;
    }

    std::string json((size_t)sz.QuadPart, 0);
    DWORD read = 0;
    ReadFile(hFile, &json[0], (DWORD)sz.QuadPart, &read, nullptr);
    CloseHandle(hFile);

    // Find uri in buffers
    std::vector<uint8_t> binBuffer;
    size_t bPos = json.find("\"buffers\"");
    if (bPos != std::string::npos) {
        size_t uPos = json.find("\"uri\"", bPos);
        if (uPos != std::string::npos) {
            size_t colon = json.find(':', uPos);
            size_t q1 = json.find('"', colon);
            size_t q2 = (q1 != std::string::npos) ? json.find('"', q1 + 1) : std::string::npos;
            if (q1 != std::string::npos && q2 != std::string::npos) {
                std::string uri = json.substr(q1 + 1, q2 - q1 - 1);
                if (uri.rfind("data:", 0) == 0) {
                    size_t comma = uri.find(',');
                    if (comma != std::string::npos) {
                        std::string b64 = uri.substr(comma + 1);
                        DWORD outLen = 0;
                        if (CryptStringToBinaryA(b64.c_str(), (DWORD)b64.size(), CRYPT_STRING_BASE64, nullptr, &outLen,
                                                 nullptr, nullptr)) {
                            binBuffer.resize(outLen);
                            CryptStringToBinaryA(b64.c_str(), (DWORD)b64.size(), CRYPT_STRING_BASE64, binBuffer.data(),
                                                 &outLen, nullptr, nullptr);
                        }
                    }
                } else {
                    wchar_t wUri[MAX_PATH];
                    MultiByteToWideChar(CP_UTF8, 0, uri.c_str(), -1, wUri, MAX_PATH);
                    std::wstring fullBinPath = filePath;
                    size_t slash = fullBinPath.find_last_of(L"\\/");
                    if (slash != std::wstring::npos) {
                        fullBinPath = fullBinPath.substr(0, slash + 1) + wUri;
                    } else {
                        fullBinPath = wUri;
                    }
                    HANDLE hBin = CreateFileW(fullBinPath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
                    if (hBin != INVALID_HANDLE_VALUE) {
                        LARGE_INTEGER binSz{};
                        if (GetFileSizeEx(hBin, &binSz) && binSz.QuadPart > 0 && binSz.QuadPart < 250 * 1024 * 1024) {
                            binBuffer.resize((size_t)binSz.QuadPart);
                            DWORD binRead = 0;
                            ReadFile(hBin, binBuffer.data(), (DWORD)binSz.QuadPart, &binRead, nullptr);
                        }
                        CloseHandle(hBin);
                    }
                }
            }
        }
    }

    if (binBuffer.empty()) return false;
    return ParseGltfCommon(json, binBuffer.data(), binBuffer.size(), outMesh);
}

static bool LoadGltfStream(IStream* stream, MeshData& outMesh) {
    if (!stream) return false;
    STATSTG stat{};
    std::wstring streamPath;
    if (SUCCEEDED(stream->Stat(&stat, STATFLAG_DEFAULT)) && stat.pwcsName) {
        streamPath = stat.pwcsName;
        CoTaskMemFree(stat.pwcsName);
    } else {
        if (FAILED(stream->Stat(&stat, STATFLAG_NONAME))) return false;
    }

    if (streamPath.find_last_of(L"\\/") == std::wstring::npos) {
        static const GUID IID_IFileHandleProvider_Local = {
            0xe442f963, 0xf611, 0x4778, {0xbc, 0x11, 0x0c, 0xe9, 0x0e, 0x31, 0x96, 0x93}};
        struct IFileHandleProviderLocal : public IUnknown {
            virtual HRESULT STDMETHODCALLTYPE GetHandle(HANDLE* phFile) = 0;
        };
        IFileHandleProviderLocal* fhp = nullptr;
        if (SUCCEEDED(stream->QueryInterface(IID_IFileHandleProvider_Local, (void**)&fhp)) && fhp) {
            HANDLE hFile = INVALID_HANDLE_VALUE;
            if (SUCCEEDED(fhp->GetHandle(&hFile)) && hFile != INVALID_HANDLE_VALUE) {
                wchar_t finalPath[MAX_PATH];
                DWORD len = GetFinalPathNameByHandleW(hFile, finalPath, MAX_PATH, FILE_NAME_NORMALIZED);
                if (len > 0 && len < MAX_PATH) {
                    streamPath = (wcsncmp(finalPath, L"\\\\?\\", 4) == 0) ? (finalPath + 4) : finalPath;
                }
            }
            fhp->Release();
        }
    }

    std::vector<uint8_t> jsonBuf;
    if (!ReadFullStream(stream, jsonBuf, 50 * 1024 * 1024)) return false;
    std::string json((const char*)jsonBuf.data(), jsonBuf.size());

    std::vector<uint8_t> binBuffer;
    size_t bPos = json.find("\"buffers\"");
    if (bPos != std::string::npos) {
        size_t uPos = json.find("\"uri\"", bPos);
        if (uPos != std::string::npos) {
            size_t colon = json.find(':', uPos);
            size_t q1 = json.find('"', colon);
            size_t q2 = (q1 != std::string::npos) ? json.find('"', q1 + 1) : std::string::npos;
            if (q1 != std::string::npos && q2 != std::string::npos) {
                std::string uri = json.substr(q1 + 1, q2 - q1 - 1);
                if (uri.rfind("data:", 0) == 0) {
                    size_t comma = uri.find(',');
                    if (comma != std::string::npos) {
                        std::string b64 = uri.substr(comma + 1);
                        DWORD outLen = 0;
                        if (CryptStringToBinaryA(b64.c_str(), (DWORD)b64.size(), CRYPT_STRING_BASE64, nullptr, &outLen,
                                                 nullptr, nullptr)) {
                            binBuffer.resize(outLen);
                            CryptStringToBinaryA(b64.c_str(), (DWORD)b64.size(), CRYPT_STRING_BASE64, binBuffer.data(),
                                                 &outLen, nullptr, nullptr);
                        }
                    }
                } else {
                    wchar_t wUri[MAX_PATH];
                    MultiByteToWideChar(CP_UTF8, 0, uri.c_str(), -1, wUri, MAX_PATH);

                    std::vector<std::wstring> candidates;
                    if (!streamPath.empty()) {
                        size_t slash = streamPath.find_last_of(L"\\/");
                        if (slash != std::wstring::npos) {
                            candidates.push_back(streamPath.substr(0, slash + 1) + wUri);
                        } else {
                            candidates.push_back(wUri);
                        }
                    }
                    candidates.push_back(wUri);
                    candidates.push_back(std::wstring(L"Files\\") + wUri);
                    candidates.push_back(std::wstring(L"..\\Files\\") + wUri);
                    candidates.push_back(std::wstring(L"Samples\\") + wUri);
                    candidates.push_back(std::wstring(L"..\\Samples\\") + wUri);

                    wchar_t modPath[MAX_PATH];
                    if (GetModuleFileNameW(nullptr, modPath, MAX_PATH)) {
                        size_t slash = std::wstring(modPath).find_last_of(L"\\/");
                        if (slash != std::wstring::npos) {
                            candidates.push_back(std::wstring(modPath).substr(0, slash + 1) + wUri);
                            candidates.push_back(std::wstring(modPath).substr(0, slash + 1) + L"Files\\" + wUri);
                        }
                    }

                    for (const auto& fullBinPath : candidates) {
                        HANDLE hBin = CreateFileW(fullBinPath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
                        if (hBin != INVALID_HANDLE_VALUE) {
                            LARGE_INTEGER binSz{};
                            if (GetFileSizeEx(hBin, &binSz) && binSz.QuadPart > 0 &&
                                binSz.QuadPart < 250 * 1024 * 1024) {
                                binBuffer.resize((size_t)binSz.QuadPart);
                                DWORD binRead = 0;
                                ReadFile(hBin, binBuffer.data(), (DWORD)binSz.QuadPart, &binRead, nullptr);
                            }
                            CloseHandle(hBin);
                            if (!binBuffer.empty()) break;
                        }
                    }
                }
            }
        }
    }

    if (binBuffer.empty()) return false;
    return ParseGltfCommon(json, binBuffer.data(), binBuffer.size(), outMesh);
}

// LZ4 block decompressor for OpenUSD crate compressed streams
static bool Lz4Decompress(const uint8_t* src, size_t srcLen, std::vector<uint8_t>& dst, size_t maxUncomp) {
    dst.clear();
    dst.reserve(maxUncomp > 0 ? maxUncomp : srcLen * 4);
    size_t ip = 0;
    while (ip < srcLen) {
        uint8_t token = src[ip++];
        size_t litLen = token >> 4;
        if (litLen == 15) {
            while (ip < srcLen) {
                uint8_t s = src[ip++];
                litLen += s;
                if (s != 255) break;
            }
        }
        if (ip + litLen > srcLen) break;
        dst.insert(dst.end(), src + ip, src + ip + litLen);
        ip += litLen;
        if (ip >= srcLen) break;

        if (ip + 2 > srcLen) break;
        uint16_t offset = (uint16_t)src[ip] | ((uint16_t)src[ip + 1] << 8);
        ip += 2;
        if (offset == 0) return false;

        size_t matchLen = token & 0x0F;
        if (matchLen == 15) {
            while (ip < srcLen) {
                uint8_t s = src[ip++];
                matchLen += s;
                if (s != 255) break;
            }
        }
        matchLen += 4;

        if (offset > dst.size()) return false;
        size_t matchStart = dst.size() - offset;
        for (size_t m = 0; m < matchLen; ++m) {
            dst.push_back(dst[matchStart + m]);
        }
        if (maxUncomp > 0 && dst.size() >= maxUncomp) break;
    }
    return !dst.empty();
}

static bool DecodeCrateInts(const uint8_t* compStream, size_t compSize, size_t count, std::vector<int32_t>& outInts) {
    outInts.clear();
    if (count == 0) return true;
    if (!compStream || compSize == 0) return false;

    const uint8_t* lz4Src = compStream;
    size_t lz4Len = compSize;
    if (compStream[0] == 0) {
        lz4Src = compStream + 1;
        lz4Len = compSize - 1;
    }

    std::vector<uint8_t> dec;
    if (!Lz4Decompress(lz4Src, lz4Len, dec, count * 4 + 4 + (count + 3) / 4)) {
        return false;
    }

    size_t ctrlBytes = (count + 3) / 4;
    if (dec.size() < 4 + ctrlBytes) return false;

    int32_t commonVal = *(const int32_t*)&dec[0];
    const uint8_t* codes = &dec[4];
    const uint8_t* payload = &dec[4 + ctrlBytes];
    size_t payloadAvail = dec.size() - (4 + ctrlBytes);
    size_t pPay = 0;

    outInts.reserve(count);
    int32_t curVal = 0;

    for (size_t k = 0; k < count; ++k) {
        uint8_t code = (codes[k / 4] >> ((k % 4) * 2)) & 3;
        int32_t delta = 0;
        if (code == 0) {
            delta = commonVal;
        } else if (code == 1) {
            if (pPay >= payloadAvail) return false;
            delta = (int8_t)payload[pPay++];
        } else if (code == 2) {
            if (pPay + 2 > payloadAvail) return false;
            delta = *(const int16_t*)&payload[pPay];
            pPay += 2;
        } else if (code == 3) {
            if (pPay + 4 > payloadAvail) return false;
            delta = *(const int32_t*)&payload[pPay];
            pPay += 4;
        }
        curVal += delta;
        outInts.push_back(curVal);
    }
    return true;
}

struct CrateSection {
    uint64_t start = 0;
    uint64_t size = 0;
};

struct CrateValueRep {
    uint16_t typeFlags = 0;
    uint64_t payload = 0;

    uint8_t typeCode() const { return (uint8_t)(typeFlags & 0xFF); }
    bool isArray() const { return (typeFlags & 0x8000) != 0; }
    bool isInline() const { return (typeFlags & 0x4000) != 0; }
    bool isCompressed() const { return (typeFlags & 0x2000) != 0; }
};

static bool ParseUsdcMesh(const uint8_t* pData, size_t dataLen, MeshData& outMesh) {
    if (!pData || dataLen < 64) return false;
    if (memcmp(pData, "PXR-USDC", 8) != 0) return false;

    uint64_t tocOffset = *(const uint64_t*)&pData[16];
    if (tocOffset + 8 > dataLen) return false;

    uint64_t numSections = *(const uint64_t*)&pData[tocOffset];
    if (tocOffset + 8 + numSections * 32 > dataLen) return false;

    std::unordered_map<std::string, CrateSection> sections;
    size_t tocPtr = (size_t)tocOffset + 8;
    for (uint64_t s = 0; s < numSections; ++s) {
        char sName[17] = {};
        memcpy(sName, &pData[tocPtr], 16);
        sName[16] = '\0';
        uint64_t sStart = *(const uint64_t*)&pData[tocPtr + 16];
        uint64_t sSize = *(const uint64_t*)&pData[tocPtr + 24];
        sections[std::string(sName)] = {sStart, sSize};
        tocPtr += 32;
    }

    if (sections.find("TOKENS") == sections.end() || sections.find("FIELDS") == sections.end() ||
        sections.find("FIELDSETS") == sections.end() || sections.find("PATHS") == sections.end() ||
        sections.find("SPECS") == sections.end()) {
        return false;
    }

    // 1. TOKENS
    const auto& tokSec = sections["TOKENS"];
    if (tokSec.start + 24 > dataLen || tokSec.start + tokSec.size > dataLen) return false;
    uint64_t numTokens = *(const uint64_t*)&pData[tokSec.start];
    uint64_t uncompTokensSize = *(const uint64_t*)&pData[tokSec.start + 8];
    uint64_t compTokensSize = *(const uint64_t*)&pData[tokSec.start + 16];

    std::vector<std::string> tokens;
    tokens.reserve((size_t)numTokens);
    if (compTokensSize > 0 && tokSec.start + 24 + compTokensSize <= dataLen) {
        const uint8_t* tComp = &pData[tokSec.start + 24];
        const uint8_t* lz4T = (tComp[0] == 0) ? tComp + 1 : tComp;
        size_t lz4Sz = (tComp[0] == 0) ? (size_t)compTokensSize - 1 : (size_t)compTokensSize;
        std::vector<uint8_t> tDec;
        if (Lz4Decompress(lz4T, lz4Sz, tDec, (size_t)uncompTokensSize)) {
            size_t startIdx = 0;
            for (size_t b = 0; b < tDec.size(); ++b) {
                if (tDec[b] == '\0') {
                    tokens.emplace_back((const char*)&tDec[startIdx], b - startIdx);
                    startIdx = b + 1;
                    if (tokens.size() == numTokens) break;
                }
            }
        }
    }

    // 2. FIELDS
    const auto& fldSec = sections["FIELDS"];
    if (fldSec.start + 16 > dataLen || fldSec.start + fldSec.size > dataLen) return false;
    uint64_t numFields = *(const uint64_t*)&pData[fldSec.start];
    uint64_t compFldTokens = *(const uint64_t*)&pData[fldSec.start + 8];
    if (fldSec.start + 16 + compFldTokens > dataLen) return false;

    std::vector<int32_t> fieldTokens;
    if (!DecodeCrateInts(&pData[fldSec.start + 16], (size_t)compFldTokens, (size_t)numFields, fieldTokens)) {
        return false;
    }

    size_t repsStart = (size_t)fldSec.start + 16 + (size_t)compFldTokens;
    if (repsStart + 8 > dataLen) return false;
    uint64_t repsCompSize = *(const uint64_t*)&pData[repsStart];
    repsStart += 8;
    if (repsStart + repsCompSize > dataLen) return false;

    std::vector<CrateValueRep> fieldReps;
    fieldReps.reserve((size_t)numFields);
    if (repsCompSize == numFields * 8) {
        for (size_t f = 0; f < numFields; ++f) {
            uint64_t raw = *(const uint64_t*)&pData[repsStart + f * 8];
            fieldReps.push_back({(uint16_t)(raw >> 48), raw & 0x0000FFFFFFFFFFFFULL});
        }
    } else {
        const uint8_t* rSrc = &pData[repsStart];
        const uint8_t* lz4R = (rSrc[0] == 0) ? rSrc + 1 : rSrc;
        size_t lz4RSz = (rSrc[0] == 0) ? (size_t)repsCompSize - 1 : (size_t)repsCompSize;
        std::vector<uint8_t> rDec;
        if (!Lz4Decompress(lz4R, lz4RSz, rDec, (size_t)numFields * 8)) return false;
        if (rDec.size() < numFields * 8) return false;
        for (size_t f = 0; f < numFields; ++f) {
            uint64_t raw = *(const uint64_t*)&rDec[f * 8];
            fieldReps.push_back({(uint16_t)(raw >> 48), raw & 0x0000FFFFFFFFFFFFULL});
        }
    }

    // 3. FIELDSETS
    const auto& fsSec = sections["FIELDSETS"];
    if (fsSec.start + 16 > dataLen || fsSec.start + fsSec.size > dataLen) return false;
    uint64_t numFsInts = *(const uint64_t*)&pData[fsSec.start];
    uint64_t compFs = *(const uint64_t*)&pData[fsSec.start + 8];
    if (fsSec.start + 16 + compFs > dataLen) return false;

    std::vector<int32_t> fieldsets;
    if (!DecodeCrateInts(&pData[fsSec.start + 16], (size_t)compFs, (size_t)numFsInts, fieldsets)) {
        return false;
    }

    // 4. PATHS
    const auto& pathSec = sections["PATHS"];
    if (pathSec.start + 16 > dataLen || pathSec.start + pathSec.size > dataLen) return false;
    uint64_t numPaths = *(const uint64_t*)&pData[pathSec.start];
    size_t pathPtr = (size_t)pathSec.start + 16;

    if (pathPtr + 8 > dataLen) return false;
    uint64_t c1 = *(const uint64_t*)&pData[pathPtr];
    pathPtr += 8;
    if (pathPtr + c1 > dataLen) return false;
    std::vector<int32_t> pathIndexes;
    if (!DecodeCrateInts(&pData[pathPtr], (size_t)c1, (size_t)numPaths, pathIndexes)) return false;
    pathPtr += (size_t)c1;

    if (pathPtr + 8 > dataLen) return false;
    uint64_t c2 = *(const uint64_t*)&pData[pathPtr];
    pathPtr += 8;
    if (pathPtr + c2 > dataLen) return false;
    std::vector<int32_t> elemTokens;
    if (!DecodeCrateInts(&pData[pathPtr], (size_t)c2, (size_t)numPaths, elemTokens)) return false;
    pathPtr += (size_t)c2;

    if (pathPtr + 8 > dataLen) return false;
    uint64_t c3 = *(const uint64_t*)&pData[pathPtr];
    pathPtr += 8;
    if (pathPtr + c3 > dataLen) return false;
    std::vector<int32_t> jumps;
    if (!DecodeCrateInts(&pData[pathPtr], (size_t)c3, (size_t)numPaths, jumps)) return false;

    std::vector<std::string> fullPaths(numPaths);
    auto buildPaths = [&](auto& self, size_t curIndex, std::string parentPath) -> void {
        while (curIndex < numPaths) {
            size_t thisIndex = curIndex++;
            int32_t tokIdx = elemTokens[thisIndex];
            bool isProp = (tokIdx < 0);
            uint32_t tId = (uint32_t)(isProp ? -tokIdx : tokIdx);
            std::string elemStr = (tId < tokens.size()) ? tokens[tId] : "";

            std::string fullPath;
            if (parentPath.empty()) {
                fullPath = "/";
            } else if (isProp) {
                fullPath = parentPath + "." + elemStr;
            } else {
                fullPath = (parentPath == "/") ? ("/" + elemStr) : (parentPath + "/" + elemStr);
            }

            uint32_t pIdx = (uint32_t)pathIndexes[thisIndex];
            if (pIdx < numPaths) {
                fullPaths[pIdx] = fullPath;
            }

            int32_t jump = jumps[thisIndex];
            bool hasChild = (jump > 0) || (jump == -1);
            bool hasSibling = (jump >= 0);

            if (hasChild && hasSibling) {
                self(self, thisIndex + 1, fullPath);
                curIndex = (size_t)(thisIndex + jump);
            } else if (hasChild) {
                parentPath = fullPath;
            } else if (hasSibling) {
                // keep parentPath for sibling
            } else {
                break;
            }
        }
    };
    buildPaths(buildPaths, 0, "");

    // 5. SPECS
    const auto& specSec = sections["SPECS"];
    if (specSec.start + 8 > dataLen || specSec.start + specSec.size > dataLen) return false;
    uint64_t numSpecs = *(const uint64_t*)&pData[specSec.start];
    size_t specPtr = (size_t)specSec.start + 8;

    if (specPtr + 8 > dataLen) return false;
    uint64_t sc1 = *(const uint64_t*)&pData[specPtr];
    specPtr += 8;
    std::vector<int32_t> specPaths;
    if (!DecodeCrateInts(&pData[specPtr], (size_t)sc1, (size_t)numSpecs, specPaths)) return false;
    specPtr += (size_t)sc1;

    if (specPtr + 8 > dataLen) return false;
    uint64_t sc2 = *(const uint64_t*)&pData[specPtr];
    specPtr += 8;
    std::vector<int32_t> specFieldsets;
    if (!DecodeCrateInts(&pData[specPtr], (size_t)sc2, (size_t)numSpecs, specFieldsets)) return false;
    specPtr += (size_t)sc2;

    if (specPtr + 8 > dataLen) return false;
    uint64_t sc3 = *(const uint64_t*)&pData[specPtr];
    specPtr += 8;
    std::vector<int32_t> specTypes;
    if (!DecodeCrateInts(&pData[specPtr], (size_t)sc3, (size_t)numSpecs, specTypes)) return false;

    // Check upAxis from root spec (path index 0)
    bool isZUp = false;
    for (size_t sp = 0; sp < numSpecs; ++sp) {
        if (specPaths[sp] == 0) {
            int32_t fsIdx = specFieldsets[sp];
            if (fsIdx >= 0 && (size_t)fsIdx < fieldsets.size()) {
                for (size_t cur = (size_t)fsIdx; cur < fieldsets.size() && fieldsets[cur] != -1; ++cur) {
                    int32_t fIdx = fieldsets[cur];
                    if (fIdx >= 0 && (size_t)fIdx < fieldTokens.size()) {
                        int32_t tIdx = fieldTokens[fIdx];
                        if (tIdx >= 0 && (size_t)tIdx < tokens.size() && tokens[tIdx] == "upAxis") {
                            CrateValueRep rep = fieldReps[fIdx];
                            if (rep.payload < tokens.size()) {
                                if (tokens[rep.payload] == "Z") isZUp = true;
                            }
                        }
                    }
                }
            }
        }
    }

    // Map each spec path string to its spec index
    std::unordered_map<std::string, size_t> pathToSpec;
    std::vector<std::string> meshPrimPaths;

    for (size_t sp = 0; sp < numSpecs; ++sp) {
        int32_t pIdx = specPaths[sp];
        if (pIdx >= 0 && (size_t)pIdx < fullPaths.size()) {
            const std::string& pStr = fullPaths[pIdx];
            pathToSpec[pStr] = sp;

            // Check if this spec defines a Mesh prim
            int32_t fsIdx = specFieldsets[sp];
            if (fsIdx >= 0 && (size_t)fsIdx < fieldsets.size()) {
                for (size_t cur = (size_t)fsIdx; cur < fieldsets.size() && fieldsets[cur] != -1; ++cur) {
                    int32_t fIdx = fieldsets[cur];
                    if (fIdx >= 0 && (size_t)fIdx < fieldTokens.size()) {
                        int32_t tIdx = fieldTokens[fIdx];
                        if (tIdx >= 0 && (size_t)tIdx < tokens.size() && tokens[tIdx] == "typeName") {
                            CrateValueRep rep = fieldReps[fIdx];
                            if (rep.payload < tokens.size() && tokens[rep.payload] == "Mesh") {
                                meshPrimPaths.push_back(pStr);
                            }
                        }
                    }
                }
            }
        }
    }

    auto getPropertyDefaultRep = [&](const std::string& propPath, CrateValueRep& outRep) -> bool {
        auto it = pathToSpec.find(propPath);
        if (it == pathToSpec.end()) return false;
        size_t sp = it->second;
        int32_t fsIdx = specFieldsets[sp];
        if (fsIdx < 0 || (size_t)fsIdx >= fieldsets.size()) return false;
        for (size_t cur = (size_t)fsIdx; cur < fieldsets.size() && fieldsets[cur] != -1; ++cur) {
            int32_t fIdx = fieldsets[cur];
            if (fIdx >= 0 && (size_t)fIdx < fieldTokens.size()) {
                int32_t tIdx = fieldTokens[fIdx];
                if (tIdx >= 0 && (size_t)tIdx < tokens.size() && tokens[tIdx] == "default") {
                    outRep = fieldReps[fIdx];
                    return true;
                }
            }
        }
        return false;
    };

    auto readIntArray = [&](const CrateValueRep& rep, std::vector<int32_t>& outInts) -> bool {
        outInts.clear();
        if (rep.payload + 8 > dataLen) return false;
        uint64_t count = *(const uint64_t*)&pData[rep.payload];
        if (count == 0) return true;
        if (count > 5000000) return false;

        if (rep.isCompressed()) {
            if (rep.payload + 16 > dataLen) return false;
            uint64_t compSize = *(const uint64_t*)&pData[rep.payload + 8];
            if (rep.payload + 16 + compSize > dataLen) return false;
            return DecodeCrateInts(&pData[rep.payload + 16], (size_t)compSize, (size_t)count, outInts);
        } else {
            if (rep.payload + 8 + count * 4 > dataLen) return false;
            outInts.resize((size_t)count);
            memcpy(outInts.data(), &pData[rep.payload + 8], (size_t)count * 4);
            return true;
        }
    };

    outMesh.vertices.clear();
    outMesh.indices.clear();
    outMesh.bMin = XMFLOAT3(1e9f, 1e9f, 1e9f);
    outMesh.bMax = XMFLOAT3(-1e9f, -1e9f, -1e9f);

    for (const auto& meshPath : meshPrimPaths) {
        CrateValueRep ptsRep{};
        if (!getPropertyDefaultRep(meshPath + ".points", ptsRep)) continue;

        if (ptsRep.payload + 8 > dataLen) continue;
        uint64_t ptCount = *(const uint64_t*)&pData[ptsRep.payload];
        if (ptCount == 0 || ptCount > 5000000) continue;
        if (ptsRep.payload + 8 + ptCount * 12 > dataLen) continue;
        const float* pPos = (const float*)&pData[ptsRep.payload + 8];

        uint32_t baseVertex = (uint32_t)outMesh.vertices.size();
        for (uint64_t v = 0; v < ptCount; ++v) {
            float x = pPos[v * 3];
            float y = pPos[v * 3 + 1];
            float z = pPos[v * 3 + 2];
            if (isZUp) {
                float tmp = y;
                y = z;
                z = -tmp;
            }
            // 180-deg horizontal flip (-x, y, -z)
            Vertex3D vert{};
            vert.pos = XMFLOAT3(-x, y, -z);
            vert.normal = XMFLOAT3(0, 1, 0);

            if (x < outMesh.bMin.x) outMesh.bMin.x = x;
            if (x > outMesh.bMax.x) outMesh.bMax.x = x;
            if (y < outMesh.bMin.y) outMesh.bMin.y = y;
            if (y > outMesh.bMax.y) outMesh.bMax.y = y;
            if (z < outMesh.bMin.z) outMesh.bMin.z = z;
            if (z > outMesh.bMax.z) outMesh.bMax.z = z;

            outMesh.vertices.push_back(vert);
        }

        CrateValueRep idxRep{};
        if (!getPropertyDefaultRep(meshPath + ".faceVertexIndices", idxRep)) continue;
        std::vector<int32_t> indices;
        if (!readIntArray(idxRep, indices) || indices.empty()) continue;

        CrateValueRep cntRep{};
        std::vector<int32_t> counts;
        bool hasCounts = getPropertyDefaultRep(meshPath + ".faceVertexCounts", cntRep) &&
                         readIntArray(cntRep, counts) && !counts.empty();

        if (hasCounts) {
            size_t idxPtr = 0;
            for (int32_t fc : counts) {
                if (fc < 3) {
                    idxPtr += (size_t)std::max(0, (int)fc);
                    continue;
                }
                if (idxPtr + fc > indices.size()) break;
                for (int32_t k = 1; k + 1 < fc; ++k) {
                    int32_t i0 = indices[idxPtr];
                    int32_t i1 = indices[idxPtr + k];
                    int32_t i2 = indices[idxPtr + k + 1];
                    if (i0 >= 0 && (uint32_t)i0 < ptCount && i1 >= 0 && (uint32_t)i1 < ptCount && i2 >= 0 &&
                        (uint32_t)i2 < ptCount) {
                        outMesh.indices.push_back(baseVertex + (uint32_t)i0);
                        outMesh.indices.push_back(baseVertex + (uint32_t)i1);
                        outMesh.indices.push_back(baseVertex + (uint32_t)i2);
                    }
                }
                idxPtr += (size_t)fc;
            }
        } else {
            for (size_t i = 0; i + 2 < indices.size(); i += 3) {
                int32_t i0 = indices[i];
                int32_t i1 = indices[i + 1];
                int32_t i2 = indices[i + 2];
                if (i0 >= 0 && (uint32_t)i0 < ptCount && i1 >= 0 && (uint32_t)i1 < ptCount && i2 >= 0 &&
                    (uint32_t)i2 < ptCount) {
                    outMesh.indices.push_back(baseVertex + (uint32_t)i0);
                    outMesh.indices.push_back(baseVertex + (uint32_t)i1);
                    outMesh.indices.push_back(baseVertex + (uint32_t)i2);
                }
            }
        }
    }

    if (outMesh.vertices.empty() || outMesh.indices.empty()) return false;

    GenerateMeshNormals(outMesh);
    return true;
}

static bool ParseUsdaMesh(const char* data, size_t size, MeshData& outMesh) {
    if (!data || size < 20) return false;
    const char* end = data + size;

    const char* pPoints = strstr(data, "points");
    if (!pPoints) return false;
    const char* pPointsOpen = strchr(pPoints, '[');
    if (!pPointsOpen || pPointsOpen >= end) return false;

    const char* cp = pPointsOpen + 1;
    std::vector<Vertex3D> vertices;
    vertices.reserve(16384);

    while (cp < end) {
        while (cp < end && (*cp == ' ' || *cp == '\t' || *cp == '\r' || *cp == '\n' || *cp == ','))
            ++cp;
        if (cp >= end || *cp == ']') break;
        if (*cp == '(') {
            ++cp;
            char* endNum = nullptr;
            float x = strtof(cp, &endNum);
            cp = endNum;
            while (*cp == ' ' || *cp == ',')
                cp++;
            float y = strtof(cp, &endNum);
            cp = endNum;
            while (*cp == ' ' || *cp == ',')
                cp++;
            float z = strtof(cp, &endNum);
            cp = endNum;
            while (cp < end && *cp != ')')
                ++cp;
            if (cp < end && *cp == ')') ++cp;

            Vertex3D v{};
            v.pos = {x, y, z};
            v.normal = {0, 0, 0};
            vertices.push_back(v);
        } else {
            ++cp;
        }
    }

    if (vertices.empty()) return false;

    std::vector<int> faceCounts;
    const char* pCounts = strstr(data, "faceVertexCounts");
    if (pCounts) {
        const char* pCountsOpen = strchr(pCounts, '[');
        if (pCountsOpen && pCountsOpen < end) {
            const char* cntP = pCountsOpen + 1;
            while (cntP < end) {
                while (cntP < end && (*cntP == ' ' || *cntP == '\t' || *cntP == '\r' || *cntP == '\n' || *cntP == ','))
                    ++cntP;
                if (cntP >= end || *cntP == ']') break;
                char* nextN = nullptr;
                long c = strtol(cntP, &nextN, 10);
                if (nextN > cntP) {
                    faceCounts.push_back((int)c);
                    cntP = nextN;
                } else {
                    ++cntP;
                }
            }
        }
    }

    const char* pIndices = strstr(data, "faceVertexIndices");
    if (!pIndices) return false;
    const char* pIndicesOpen = strchr(pIndices, '[');
    if (!pIndicesOpen || pIndicesOpen >= end) return false;

    const char* ip = pIndicesOpen + 1;
    std::vector<uint32_t> rawIndices;
    rawIndices.reserve(vertices.size() * 3);

    while (ip < end) {
        while (ip < end && (*ip == ' ' || *ip == '\t' || *ip == '\r' || *ip == '\n' || *ip == ','))
            ++ip;
        if (ip >= end || *ip == ']') break;
        char* nextN = nullptr;
        long idx = strtol(ip, &nextN, 10);
        if (nextN > ip) {
            rawIndices.push_back((uint32_t)idx);
            ip = nextN;
        } else {
            ++ip;
        }
    }

    if (rawIndices.empty()) return false;

    std::vector<uint32_t> triangles;
    triangles.reserve(rawIndices.size());

    if (!faceCounts.empty()) {
        size_t idxOffset = 0;
        for (int cnt : faceCounts) {
            if (idxOffset + cnt > rawIndices.size()) break;
            if (cnt == 3) {
                triangles.push_back(rawIndices[idxOffset]);
                triangles.push_back(rawIndices[idxOffset + 1]);
                triangles.push_back(rawIndices[idxOffset + 2]);
            } else if (cnt == 4) {
                triangles.push_back(rawIndices[idxOffset]);
                triangles.push_back(rawIndices[idxOffset + 1]);
                triangles.push_back(rawIndices[idxOffset + 2]);
                triangles.push_back(rawIndices[idxOffset]);
                triangles.push_back(rawIndices[idxOffset + 2]);
                triangles.push_back(rawIndices[idxOffset + 3]);
            } else if (cnt > 4) {
                for (int k = 1; k + 1 < cnt; ++k) {
                    triangles.push_back(rawIndices[idxOffset]);
                    triangles.push_back(rawIndices[idxOffset + k]);
                    triangles.push_back(rawIndices[idxOffset + k + 1]);
                }
            }
            idxOffset += cnt;
        }
    } else {
        for (size_t i = 0; i + 2 < rawIndices.size(); i += 3) {
            triangles.push_back(rawIndices[i]);
            triangles.push_back(rawIndices[i + 1]);
            triangles.push_back(rawIndices[i + 2]);
        }
    }

    if (triangles.empty()) return false;

    bool isZUp = (strstr(data, "upAxis = \"Z\"") != nullptr || strstr(data, "upAxis = 'Z'") != nullptr);
    if (isZUp) {
        for (auto& v : vertices) {
            float tmp = v.pos.y;
            v.pos.y = v.pos.z;
            v.pos.z = -tmp;
        }
    }

    // 180-deg horizontal flip (-x, y, -z)
    for (auto& v : vertices) {
        v.pos.x = -v.pos.x;
        v.pos.z = -v.pos.z;
    }

    outMesh.vertices = std::move(vertices);
    outMesh.indices = std::move(triangles);

    outMesh.bMin = XMFLOAT3(1e9f, 1e9f, 1e9f);
    outMesh.bMax = XMFLOAT3(-1e9f, -1e9f, -1e9f);
    for (const auto& v : outMesh.vertices) {
        if (v.pos.x < outMesh.bMin.x) outMesh.bMin.x = v.pos.x;
        if (v.pos.x > outMesh.bMax.x) outMesh.bMax.x = v.pos.x;
        if (v.pos.y < outMesh.bMin.y) outMesh.bMin.y = v.pos.y;
        if (v.pos.y > outMesh.bMax.y) outMesh.bMax.y = v.pos.y;
        if (v.pos.z < outMesh.bMin.z) outMesh.bMin.z = v.pos.z;
        if (v.pos.z > outMesh.bMax.z) outMesh.bMax.z = v.pos.z;
    }

    GenerateMeshNormals(outMesh);
    return true;
}

static bool ParseUsdzBuffer(const uint8_t* pZip, size_t zipLen, MeshData& outMesh) {
    if (!pZip || zipLen < 64) return false;

    // Scan for candidate USD/USDC/USDA files in the ZIP archive
    for (size_t i = 0; i + 30 < zipLen; ++i) {
        if (pZip[i] == 'P' && pZip[i + 1] == 'K' && pZip[i + 2] == 0x03 && pZip[i + 3] == 0x04) {
            uint16_t nlen = *(const uint16_t*)&pZip[i + 26];
            uint16_t xlen = *(const uint16_t*)&pZip[i + 28];
            if (i + 30 + nlen <= zipLen) {
                std::string fname((const char*)&pZip[i + 30], nlen);
                if (fname.find(".usdc") != std::string::npos || fname.find(".usda") != std::string::npos ||
                    fname.find(".usd") != std::string::npos) {
                    uint32_t csize = *(const uint32_t*)&pZip[i + 18];
                    uint16_t method = *(const uint16_t*)&pZip[i + 8];
                    size_t dataOffset = i + 30 + nlen + xlen;
                    if (dataOffset + csize <= zipLen) {
                        std::vector<uint8_t> uncomp;
                        const uint8_t* pData = nullptr;
                        size_t dataLen = 0;

                        if (method == 0) {
                            pData = &pZip[dataOffset];
                            dataLen = csize;
                        } else if (method == 8) {
                            uint32_t usize = *(const uint32_t*)&pZip[i + 22];
                            if (usize > 0 && usize < 200 * 1024 * 1024) {
                                uncomp.resize(usize);
                                unsigned long destLen = usize;
                                unsigned long srcLen = csize;
                                if (puff(uncomp.data(), &destLen, &pZip[dataOffset], &srcLen) == 0) {
                                    pData = uncomp.data();
                                    dataLen = destLen;
                                }
                            }
                        }

                        if (pData && dataLen > 0) {
                            if (dataLen >= 8 && memcmp(pData, "PXR-USDC", 8) == 0) {
                                if (ParseUsdcMesh(pData, dataLen, outMesh)) return true;
                            } else {
                                if (ParseUsdaMesh((const char*)pData, dataLen, outMesh)) return true;
                            }
                        }
                    }
                }
            }
        }
    }
    return false;
}

static bool LoadUsdFile(LPCWSTR filePath, MeshData& outMesh) {
    if (!filePath || !*filePath) return false;
    HANDLE hFile =
        CreateFileW(filePath, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return false;

    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(hFile, &sz) || sz.QuadPart == 0 || sz.QuadPart > 250 * 1024 * 1024) {
        CloseHandle(hFile);
        return false;
    }

    std::vector<uint8_t> buf((size_t)sz.QuadPart);
    DWORD read = 0;
    BOOL bRead = ReadFile(hFile, buf.data(), (DWORD)buf.size(), &read, nullptr);
    CloseHandle(hFile);
    if (!bRead || read == 0) return false;

    if (read >= 8 && memcmp(buf.data(), "PXR-USDC", 8) == 0) {
        return ParseUsdcMesh(buf.data(), read, outMesh);
    }
    if (read >= 4 && buf[0] == 'P' && buf[1] == 'K' && buf[2] == 0x03 && buf[3] == 0x04) {
        return ParseUsdzBuffer(buf.data(), read, outMesh);
    }
    return ParseUsdaMesh((const char*)buf.data(), read, outMesh);
}

static bool LoadUsdStream(IStream* stream, MeshData& outMesh) {
    if (!stream) return false;
    STATSTG stat{};
    if (FAILED(stream->Stat(&stat, STATFLAG_NONAME))) return false;
    size_t sz = (size_t)stat.cbSize.QuadPart;
    if (sz == 0 || sz > 250 * 1024 * 1024) return false;

    std::vector<uint8_t> buf(sz);
    LARGE_INTEGER zero{};
    stream->Seek(zero, STREAM_SEEK_SET, nullptr);

    size_t totalRead = 0;
    while (totalRead < sz) {
        ULONG read = 0;
        HRESULT hr = stream->Read(buf.data() + totalRead, (ULONG)(sz - totalRead), &read);
        if (FAILED(hr) || read == 0) break;
        totalRead += read;
    }
    if (totalRead == 0) return false;

    if (totalRead >= 8 && memcmp(buf.data(), "PXR-USDC", 8) == 0) {
        return ParseUsdcMesh(buf.data(), totalRead, outMesh);
    }
    if (totalRead >= 4 && buf[0] == 'P' && buf[1] == 'K' && buf[2] == 0x03 && buf[3] == 0x04) {
        return ParseUsdzBuffer(buf.data(), totalRead, outMesh);
    }
    return ParseUsdaMesh((const char*)buf.data(), totalRead, outMesh);
}

static bool LoadUsdzFile(LPCWSTR filePath, MeshData& outMesh) {
    if (!filePath || !*filePath) return false;
    HANDLE hFile =
        CreateFileW(filePath, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return false;

    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(hFile, &sz) || sz.QuadPart == 0 || sz.QuadPart > 250 * 1024 * 1024) {
        CloseHandle(hFile);
        return false;
    }

    std::vector<uint8_t> buf((size_t)sz.QuadPart);
    DWORD read = 0;
    BOOL bRead = ReadFile(hFile, buf.data(), (DWORD)buf.size(), &read, nullptr);
    CloseHandle(hFile);
    if (!bRead || read == 0) return false;

    return ParseUsdzBuffer(buf.data(), read, outMesh);
}

static bool LoadUsdzStream(IStream* stream, MeshData& outMesh) {
    if (!stream) return false;
    STATSTG stat{};
    if (FAILED(stream->Stat(&stat, STATFLAG_NONAME))) return false;
    size_t sz = (size_t)stat.cbSize.QuadPart;
    if (sz == 0 || sz > 250 * 1024 * 1024) return false;

    std::vector<uint8_t> buf(sz);
    LARGE_INTEGER zero{};
    stream->Seek(zero, STREAM_SEEK_SET, nullptr);

    size_t totalRead = 0;
    while (totalRead < sz) {
        ULONG read = 0;
        HRESULT hr = stream->Read(buf.data() + totalRead, (ULONG)(sz - totalRead), &read);
        if (FAILED(hr) || read == 0) break;
        totalRead += read;
    }
    if (totalRead == 0) return false;

    return ParseUsdzBuffer(buf.data(), totalRead, outMesh);
}

static bool LoadGlbFile(LPCWSTR filePath, MeshData& outMesh) {
    if (!filePath || !*filePath) return false;
    HANDLE hFile =
        CreateFileW(filePath, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return false;

    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(hFile, &sz) || sz.QuadPart == 0 || sz.QuadPart > 250 * 1024 * 1024) {
        CloseHandle(hFile);
        return false;
    }

    std::vector<uint8_t> buf((size_t)sz.QuadPart);
    DWORD read = 0;
    BOOL bRead = ReadFile(hFile, buf.data(), (DWORD)buf.size(), &read, nullptr);
    CloseHandle(hFile);
    if (!bRead || read == 0) return false;

    return ParseGlbBuffer(buf.data(), read, outMesh);
}

static bool LoadGlbStream(IStream* stream, MeshData& outMesh) {
    if (!stream) return false;
    STATSTG stat{};
    if (FAILED(stream->Stat(&stat, STATFLAG_NONAME))) return false;
    size_t sz = (size_t)stat.cbSize.QuadPart;
    if (sz == 0 || sz > 250 * 1024 * 1024) return false;

    std::vector<uint8_t> buf(sz);
    LARGE_INTEGER zero{};
    stream->Seek(zero, STREAM_SEEK_SET, nullptr);

    size_t totalRead = 0;
    while (totalRead < sz) {
        ULONG read = 0;
        HRESULT hr = stream->Read(buf.data() + totalRead, (ULONG)(sz - totalRead), &read);
        if (FAILED(hr) || read == 0) break;
        totalRead += read;
    }
    if (totalRead == 0) return false;

    return ParseGlbBuffer(buf.data(), totalRead, outMesh);
}

} // namespace

HRESULT RenderObjToBitmap(LPCWSTR filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    MeshData mesh;
    if (!LoadObjFile(filePath, mesh)) return E_FAIL;
    return RenderMeshToBitmapInternal(mesh, width, height, outBitmap);
}

HRESULT RenderObjStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    MeshData mesh;
    if (!LoadObjStream(stream, mesh)) return E_FAIL;
    return RenderMeshToBitmapInternal(mesh, width, height, outBitmap);
}

HRESULT RenderObjToWindow(LPCWSTR filePath, HWND hwnd) {
    MeshData mesh;
    if (!LoadObjFile(filePath, mesh)) return E_FAIL;
    return RenderMeshToWindowInternal(mesh, hwnd);
}

HRESULT RenderObjStreamToWindow(IStream* stream, HWND hwnd) {
    MeshData mesh;
    if (!LoadObjStream(stream, mesh)) return E_FAIL;
    return RenderMeshToWindowInternal(mesh, hwnd);
}

HRESULT RenderFbxToBitmap(LPCWSTR filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    MeshData mesh;
    if (!LoadFbxFile(filePath, mesh)) return E_FAIL;
    return RenderMeshToBitmapInternal(mesh, width, height, outBitmap);
}

HRESULT RenderFbxStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    MeshData mesh;
    if (!LoadFbxStream(stream, mesh)) return E_FAIL;
    return RenderMeshToBitmapInternal(mesh, width, height, outBitmap);
}

HRESULT RenderFbxToWindow(LPCWSTR filePath, HWND hwnd) {
    MeshData mesh;
    if (!LoadFbxFile(filePath, mesh)) return E_FAIL;
    return RenderMeshToWindowInternal(mesh, hwnd);
}

HRESULT RenderFbxStreamToWindow(IStream* stream, HWND hwnd) {
    MeshData mesh;
    if (!LoadFbxStream(stream, mesh)) return E_FAIL;
    return RenderMeshToWindowInternal(mesh, hwnd);
}

HRESULT RenderGlbToBitmap(LPCWSTR filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    MeshData mesh;
    if (!LoadGlbFile(filePath, mesh)) return E_FAIL;
    return RenderMeshToBitmapInternal(mesh, width, height, outBitmap);
}

HRESULT RenderGlbStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    MeshData mesh;
    if (!LoadGlbStream(stream, mesh)) return E_FAIL;
    return RenderMeshToBitmapInternal(mesh, width, height, outBitmap);
}

HRESULT RenderGlbToWindow(LPCWSTR filePath, HWND hwnd) {
    MeshData mesh;
    if (!LoadGlbFile(filePath, mesh)) return E_FAIL;
    return RenderMeshToWindowInternal(mesh, hwnd);
}

HRESULT RenderGlbStreamToWindow(IStream* stream, HWND hwnd) {
    MeshData mesh;
    if (!LoadGlbStream(stream, mesh)) return E_FAIL;
    return RenderMeshToWindowInternal(mesh, hwnd);
}

// ─────────────────────────────────────────────────────────────────────────────
// STL (Stereolithography 3D) Parser & Renderers
// ─────────────────────────────────────────────────────────────────────────────
static bool ParseStlBuffer(const char* pData, size_t fSize, MeshData& outMesh) {
    if (!pData || fSize == 0) return false;

    // Check if binary STL: 80 bytes header, 4 bytes triangle count, then 50 bytes per facet
    bool isBinary = false;
    if (fSize >= 84) {
        uint32_t numTri = 0;
        memcpy(&numTri, pData + 80, sizeof(uint32_t));
        if (numTri > 0 && 84 + (size_t)numTri * 50 <= fSize) {
            if (84 + (size_t)numTri * 50 == fSize) {
                isBinary = true;
            } else {
                for (size_t i = 0; i < 80; ++i) {
                    if (pData[i] == '\0') {
                        isBinary = true;
                        break;
                    }
                }
            }
        }
    }

    if (isBinary) {
        uint32_t numTri = 0;
        memcpy(&numTri, pData + 80, sizeof(uint32_t));
        if (numTri == 0) return false;

        outMesh.vertices.reserve((size_t)numTri * 3);
        outMesh.indices.reserve((size_t)numTri * 3);

        const uint8_t* ptr = (const uint8_t*)(pData + 84);
        const uint8_t* endPtr = (const uint8_t*)(pData + fSize);

        for (uint32_t i = 0; i < numTri; ++i) {
            if (ptr + 50 > endPtr) break;

            float rawNormal[3];
            float rawV[3][3];
            memcpy(rawNormal, ptr, 12);
            memcpy(rawV[0], ptr + 12, 12);
            memcpy(rawV[1], ptr + 24, 12);
            memcpy(rawV[2], ptr + 36, 12);
            ptr += 50; // skip 2-byte attribute count

            // STL coordinates (X=right, Y=depth, Z=up) -> DirectX LH (X=right, Y=up, Z=-depth)
            XMFLOAT3 v[3];
            for (int k = 0; k < 3; ++k) {
                v[k] = XMFLOAT3(rawV[k][0], rawV[k][2], -rawV[k][1]);
            }

            XMVECTOR p0 = XMLoadFloat3(&v[0]);
            XMVECTOR p1 = XMLoadFloat3(&v[1]);
            XMVECTOR p2 = XMLoadFloat3(&v[2]);

            // Transform normal
            XMFLOAT3 nRot(rawNormal[0], rawNormal[2], -rawNormal[1]);
            XMVECTOR fn = XMLoadFloat3(&nRot);
            if (XMVector3Equal(fn, XMVectorZero()) || XMVectorGetX(XMVector3LengthSq(fn)) < 1e-6f) {
                fn = XMVector3Cross(XMVectorSubtract(p1, p0), XMVectorSubtract(p2, p0));
            }
            fn = XMVector3Normalize(fn);
            if (XMVector3Equal(fn, XMVectorZero())) fn = XMVectorSet(0, 1, 0, 0);

            XMFLOAT3 norm;
            XMStoreFloat3(&norm, fn);

            uint32_t baseIdx = (uint32_t)outMesh.vertices.size();
            for (int k = 0; k < 3; ++k) {
                Vertex3D vert;
                vert.pos = v[k];
                vert.normal = norm;

                if (vert.pos.x < outMesh.bMin.x) outMesh.bMin.x = vert.pos.x;
                if (vert.pos.x > outMesh.bMax.x) outMesh.bMax.x = vert.pos.x;
                if (vert.pos.y < outMesh.bMin.y) outMesh.bMin.y = vert.pos.y;
                if (vert.pos.y > outMesh.bMax.y) outMesh.bMax.y = vert.pos.y;
                if (vert.pos.z < outMesh.bMin.z) outMesh.bMin.z = vert.pos.z;
                if (vert.pos.z > outMesh.bMax.z) outMesh.bMax.z = vert.pos.z;

                outMesh.vertices.push_back(vert);
                outMesh.indices.push_back(baseIdx + k);
            }
        }
        return !outMesh.vertices.empty();
    }

    // ASCII STL parser
    const char* p = pData;
    const char* end = pData + fSize;

    XMFLOAT3 curNormal(0, 1, 0);
    std::vector<XMFLOAT3> triVerts;
    triVerts.reserve(3);

    while (p < end) {
        while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n'))
            ++p;
        if (p >= end) break;

        if (p + 12 <= end && _strnicmp(p, "facet normal", 12) == 0) {
            p += 12;
            char* next = nullptr;
            float nx = strtof(p, &next);
            p = next;
            float ny = strtof(p, &next);
            p = next;
            float nz = strtof(p, &next);
            p = next;
            curNormal = XMFLOAT3(nx, nz, -ny);
            triVerts.clear();
        } else if (p + 6 <= end && _strnicmp(p, "vertex", 6) == 0 && (p[6] == ' ' || p[6] == '\t')) {
            p += 6;
            char* next = nullptr;
            float x = strtof(p, &next);
            p = next;
            float y = strtof(p, &next);
            p = next;
            float z = strtof(p, &next);
            p = next;
            triVerts.emplace_back(x, z, -y);

            if (triVerts.size() == 3) {
                XMVECTOR p0 = XMLoadFloat3(&triVerts[0]);
                XMVECTOR p1 = XMLoadFloat3(&triVerts[1]);
                XMVECTOR p2 = XMLoadFloat3(&triVerts[2]);

                XMVECTOR fn = XMLoadFloat3(&curNormal);
                if (XMVector3Equal(fn, XMVectorZero()) || XMVectorGetX(XMVector3LengthSq(fn)) < 1e-6f) {
                    fn = XMVector3Cross(XMVectorSubtract(p1, p0), XMVectorSubtract(p2, p0));
                }
                fn = XMVector3Normalize(fn);
                if (XMVector3Equal(fn, XMVectorZero())) fn = XMVectorSet(0, 1, 0, 0);

                XMFLOAT3 norm;
                XMStoreFloat3(&norm, fn);

                uint32_t baseIdx = (uint32_t)outMesh.vertices.size();
                for (int k = 0; k < 3; ++k) {
                    Vertex3D vert;
                    vert.pos = triVerts[k];
                    vert.normal = norm;

                    if (vert.pos.x < outMesh.bMin.x) outMesh.bMin.x = vert.pos.x;
                    if (vert.pos.x > outMesh.bMax.x) outMesh.bMax.x = vert.pos.x;
                    if (vert.pos.y < outMesh.bMin.y) outMesh.bMin.y = vert.pos.y;
                    if (vert.pos.y > outMesh.bMax.y) outMesh.bMax.y = vert.pos.y;
                    if (vert.pos.z < outMesh.bMin.z) outMesh.bMin.z = vert.pos.z;
                    if (vert.pos.z > outMesh.bMax.z) outMesh.bMax.z = vert.pos.z;

                    outMesh.vertices.push_back(vert);
                    outMesh.indices.push_back(baseIdx + k);
                }
                triVerts.clear();
            }
        } else {
            while (p < end && *p != '\n')
                ++p;
            if (p < end && *p == '\n') ++p;
        }
    }

    return !outMesh.vertices.empty();
}

static bool LoadStlFile(LPCWSTR path, MeshData& outMesh) {
    HANDLE hFile =
        CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return false;

    DWORD fSize = GetFileSize(hFile, nullptr);
    if (fSize == 0 || fSize == INVALID_FILE_SIZE) {
        CloseHandle(hFile);
        return false;
    }

    HANDLE hMap = CreateFileMappingW(hFile, nullptr, PAGE_READONLY, 0, 0, nullptr);
    if (!hMap) {
        CloseHandle(hFile);
        return false;
    }
    const char* pData = (const char*)MapViewOfFile(hMap, FILE_MAP_READ, 0, 0, 0);
    if (!pData) {
        CloseHandle(hMap);
        CloseHandle(hFile);
        return false;
    }

    bool ok = ParseStlBuffer(pData, fSize, outMesh);

    UnmapViewOfFile(pData);
    CloseHandle(hMap);
    CloseHandle(hFile);
    return ok;
}

static bool LoadStlStream(IStream* stream, MeshData& outMesh) {
    std::vector<uint8_t> buf;
    if (!ReadFullStream(stream, buf)) return false;
    return ParseStlBuffer((const char*)buf.data(), buf.size(), outMesh);
}

HRESULT RenderStlToBitmap(LPCWSTR filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    MeshData mesh;
    if (!LoadStlFile(filePath, mesh)) return E_FAIL;
    return RenderMeshToBitmapInternal(mesh, width, height, outBitmap);
}

HRESULT RenderStlStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    MeshData mesh;
    if (!LoadStlStream(stream, mesh)) return E_FAIL;
    return RenderMeshToBitmapInternal(mesh, width, height, outBitmap);
}

HRESULT RenderStlToWindow(LPCWSTR filePath, HWND hwnd) {
    MeshData mesh;
    if (!LoadStlFile(filePath, mesh)) return E_FAIL;
    return RenderMeshToWindowInternal(mesh, hwnd);
}

HRESULT RenderStlStreamToWindow(IStream* stream, HWND hwnd) {
    MeshData mesh;
    if (!LoadStlStream(stream, mesh)) return E_FAIL;
    return RenderMeshToWindowInternal(mesh, hwnd);
}

// -------------------------------------------------------------
// Stanford PLY (.ply) Parser
// -------------------------------------------------------------
static int GetPlyTypeSize(const std::string& t) {
    if (t == "char" || t == "uchar" || t == "int8" || t == "uint8") return 1;
    if (t == "short" || t == "ushort" || t == "int16" || t == "uint16") return 2;
    if (t == "int" || t == "uint" || t == "int32" || t == "uint32" || t == "float" || t == "float32") return 4;
    if (t == "double" || t == "float64" || t == "int64" || t == "uint64") return 8;
    return 4;
}

static bool ParsePlyBuffer(const char* pData, size_t fSize, MeshData& outMesh) {
    if (!pData || fSize < 16) return false;
    if (strncmp(pData, "ply", 3) != 0) return false;

    // Find end_header
    const char* endHeader = nullptr;
    const char* p = pData;
    const char* end = pData + fSize;

    while (p < end - 10) {
        if (*p == 'e' && strncmp(p, "end_header", 10) == 0) {
            endHeader = p + 10;
            while (endHeader < end && (*endHeader == '\r' || *endHeader == '\n' || *endHeader == ' '))
                ++endHeader;
            break;
        }
        ++p;
    }
    if (!endHeader) return false;

    std::string headerStr(pData, p - pData + 10);
    std::istringstream hss(headerStr);
    std::string line;

    bool isBinaryLE = false;
    int vertexCount = 0;
    int faceCount = 0;
    int curElement = 0; // 1 = vertex, 2 = face

    int xOffset = -1, yOffset = -1, zOffset = -1;
    bool xIsDouble = false, yIsDouble = false, zIsDouble = false;
    int vertexStride = 0;

    int faceListCountSize = 1;
    int faceListIndexSize = 4;

    while (std::getline(hss, line)) {
        std::istringstream lss(line);
        std::string token;
        if (!(lss >> token)) continue;

        if (token == "format") {
            std::string fmt;
            lss >> fmt;
            if (fmt == "binary_little_endian") isBinaryLE = true;
        } else if (token == "element") {
            std::string elemName;
            int count = 0;
            lss >> elemName >> count;
            if (elemName == "vertex") {
                curElement = 1;
                vertexCount = count;
            } else if (elemName == "face") {
                curElement = 2;
                faceCount = count;
            } else {
                curElement = 0;
            }
        } else if (token == "property") {
            if (curElement == 1) { // vertex property
                std::string type, name;
                lss >> type >> name;
                int sz = GetPlyTypeSize(type);
                if (name == "x") {
                    xOffset = vertexStride;
                    xIsDouble = (sz == 8);
                } else if (name == "y") {
                    yOffset = vertexStride;
                    yIsDouble = (sz == 8);
                } else if (name == "z") {
                    zOffset = vertexStride;
                    zIsDouble = (sz == 8);
                }
                vertexStride += sz;
            } else if (curElement == 2) { // face property
                std::string listTok, countType, idxType, name;
                lss >> listTok >> countType >> idxType >> name;
                if (listTok == "list") {
                    faceListCountSize = GetPlyTypeSize(countType);
                    faceListIndexSize = GetPlyTypeSize(idxType);
                }
            }
        }
    }

    if (vertexCount <= 0 || xOffset < 0 || yOffset < 0 || zOffset < 0) return false;

    outMesh.vertices.reserve((std::min)(vertexCount, 1000000));
    if (faceCount > 0) outMesh.indices.reserve((std::min)(faceCount * 3, 3000000));

    const char* dataPtr = endHeader;

    if (isBinaryLE) {
        if (dataPtr + (size_t)vertexCount * vertexStride > end) return false;

        for (int i = 0; i < vertexCount; ++i) {
            const char* vPtr = dataPtr + (size_t)i * vertexStride;
            float vx = xIsDouble ? (float)*(const double*)(vPtr + xOffset) : *(const float*)(vPtr + xOffset);
            float vy = yIsDouble ? (float)*(const double*)(vPtr + yOffset) : *(const float*)(vPtr + yOffset);
            float vz = zIsDouble ? (float)*(const double*)(vPtr + zOffset) : *(const float*)(vPtr + zOffset);

            // Z-up to D3D space: (x, z, -y) with 180-deg horizontal flip (-x, y, -z)
            Vertex3D v;
            v.pos = XMFLOAT3(-vx, vz, vy);
            v.normal = XMFLOAT3(0, 1, 0);

            if (v.pos.x < outMesh.bMin.x) outMesh.bMin.x = v.pos.x;
            if (v.pos.x > outMesh.bMax.x) outMesh.bMax.x = v.pos.x;
            if (v.pos.y < outMesh.bMin.y) outMesh.bMin.y = v.pos.y;
            if (v.pos.y > outMesh.bMax.y) outMesh.bMax.y = v.pos.y;
            if (v.pos.z < outMesh.bMin.z) outMesh.bMin.z = v.pos.z;
            if (v.pos.z > outMesh.bMax.z) outMesh.bMax.z = v.pos.z;

            outMesh.vertices.push_back(v);
        }

        dataPtr += (size_t)vertexCount * vertexStride;

        // Parse faces
        for (int i = 0; i < faceCount && dataPtr < end; ++i) {
            uint32_t cnt = 0;
            if (faceListCountSize == 1) {
                cnt = *(const uint8_t*)dataPtr;
                dataPtr += 1;
            } else if (faceListCountSize == 2) {
                cnt = *(const uint16_t*)dataPtr;
                dataPtr += 2;
            } else if (faceListCountSize == 4) {
                cnt = *(const uint32_t*)dataPtr;
                dataPtr += 4;
            }

            if (dataPtr + (size_t)cnt * faceListIndexSize > end) break;

            std::vector<uint32_t> fIndices(cnt);
            for (uint32_t c = 0; c < cnt; ++c) {
                uint32_t idx = 0;
                if (faceListIndexSize == 4)
                    idx = *(const uint32_t*)dataPtr;
                else if (faceListIndexSize == 2)
                    idx = *(const uint16_t*)dataPtr;
                else if (faceListIndexSize == 1)
                    idx = *(const uint8_t*)dataPtr;
                dataPtr += faceListIndexSize;
                fIndices[c] = idx;
            }

            for (uint32_t k = 1; k + 1 < cnt; ++k) {
                if (fIndices[0] < (uint32_t)vertexCount && fIndices[k] < (uint32_t)vertexCount &&
                    fIndices[k + 1] < (uint32_t)vertexCount) {
                    outMesh.indices.push_back(fIndices[0]);
                    outMesh.indices.push_back(fIndices[k]);
                    outMesh.indices.push_back(fIndices[k + 1]);
                }
            }
        }
    }

    // Convert Z-up PLY meshes (e.g. Blender/CAD exports) to Y-up when Z is clearly the vertical axis
    if (!outMesh.vertices.empty()) {
        float minY = outMesh.vertices[0].pos.y, maxY = minY;
        float minZ = outMesh.vertices[0].pos.z, maxZ = minZ;
        for (const auto& v : outMesh.vertices) {
            if (v.pos.y < minY) minY = v.pos.y;
            if (v.pos.y > maxY) maxY = v.pos.y;
            if (v.pos.z < minZ) minZ = v.pos.z;
            if (v.pos.z > maxZ) maxZ = v.pos.z;
        }
        if ((maxZ - minZ) > (maxY - minY) * 0.85f) {
            for (auto& v : outMesh.vertices) {
                float y = v.pos.y;
                v.pos.y = v.pos.z;
                v.pos.z = -y;
            }
        }
    }

    // Compute normals
    if (!outMesh.indices.empty()) {
        std::vector<XMVECTOR> accumNormals(outMesh.vertices.size(), XMVectorZero());
        for (size_t i = 0; i + 2 < outMesh.indices.size(); i += 3) {
            uint32_t i0 = outMesh.indices[i];
            uint32_t i1 = outMesh.indices[i + 1];
            uint32_t i2 = outMesh.indices[i + 2];

            XMVECTOR p0 = XMLoadFloat3(&outMesh.vertices[i0].pos);
            XMVECTOR p1 = XMLoadFloat3(&outMesh.vertices[i1].pos);
            XMVECTOR p2 = XMLoadFloat3(&outMesh.vertices[i2].pos);

            XMVECTOR fn = XMVector3Cross(XMVectorSubtract(p1, p0), XMVectorSubtract(p2, p0));
            accumNormals[i0] = XMVectorAdd(accumNormals[i0], fn);
            accumNormals[i1] = XMVectorAdd(accumNormals[i1], fn);
            accumNormals[i2] = XMVectorAdd(accumNormals[i2], fn);
        }
        for (size_t i = 0; i < outMesh.vertices.size(); ++i) {
            XMVECTOR n = XMVector3Normalize(accumNormals[i]);
            if (XMVector3Equal(n, XMVectorZero())) n = XMVectorSet(0, 1, 0, 0);
            XMStoreFloat3(&outMesh.vertices[i].normal, n);
        }
    }

    return !outMesh.vertices.empty();
}

static bool LoadPlyFile(LPCWSTR path, MeshData& outMesh) {
    HANDLE hFile =
        CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return false;

    DWORD fSize = GetFileSize(hFile, nullptr);
    if (fSize == 0 || fSize == INVALID_FILE_SIZE) {
        CloseHandle(hFile);
        return false;
    }

    HANDLE hMap = CreateFileMappingW(hFile, nullptr, PAGE_READONLY, 0, 0, nullptr);
    if (!hMap) {
        CloseHandle(hFile);
        return false;
    }
    const char* pData = (const char*)MapViewOfFile(hMap, FILE_MAP_READ, 0, 0, 0);
    if (!pData) {
        CloseHandle(hMap);
        CloseHandle(hFile);
        return false;
    }

    bool ok = ParsePlyBuffer(pData, fSize, outMesh);

    UnmapViewOfFile(pData);
    CloseHandle(hMap);
    CloseHandle(hFile);
    return ok;
}

static bool LoadPlyStream(IStream* stream, MeshData& outMesh) {
    std::vector<uint8_t> buf;
    if (!ReadFullStream(stream, buf)) return false;
    return ParsePlyBuffer((const char*)buf.data(), buf.size(), outMesh);
}

HRESULT RenderPlyToBitmap(LPCWSTR filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    MeshData mesh;
    if (!LoadPlyFile(filePath, mesh)) return E_FAIL;
    return RenderMeshToBitmapInternal(mesh, width, height, outBitmap);
}

HRESULT RenderPlyStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    MeshData mesh;
    if (!LoadPlyStream(stream, mesh)) return E_FAIL;
    return RenderMeshToBitmapInternal(mesh, width, height, outBitmap);
}

HRESULT RenderPlyToWindow(LPCWSTR filePath, HWND hwnd) {
    MeshData mesh;
    if (!LoadPlyFile(filePath, mesh)) return E_FAIL;
    return RenderMeshToWindowInternal(mesh, hwnd);
}

HRESULT RenderPlyStreamToWindow(IStream* stream, HWND hwnd) {
    MeshData mesh;
    if (!LoadPlyStream(stream, mesh)) return E_FAIL;
    return RenderMeshToWindowInternal(mesh, hwnd);
}

// -------------------------------------------------------------
// COLLADA (.dae) Parser
// -------------------------------------------------------------
static const char* find_in_range(const char* start, const char* end, const char* target, size_t tLen = 0) {
    if (!start || !end || start >= end || !target) return nullptr;
    if (tLen == 0) tLen = strlen(target);
    if (tLen == 0 || (size_t)(end - start) < tLen) return nullptr;
    const char* maxP = end - tLen;
    char first = target[0];
    for (const char* p = start; p <= maxP; ++p) {
        if (*p == first && memcmp(p, target, tLen) == 0) return p;
    }
    return nullptr;
}

static bool ParseDaeBuffer(const char* pData, size_t fSize, MeshData& outMesh) {
    if (!pData || fSize < 32) return false;
    if (strstr(pData, "<COLLADA") == nullptr && strstr(pData, "<collada") == nullptr) return false;

    const char* p = pData;
    const char* end = pData + fSize;

    outMesh.vertices.reserve(512000);
    outMesh.indices.reserve(1024000);

    while (p < end) {
        const char* meshStart = strstr(p, "<mesh");
        if (!meshStart || meshStart >= end) break;
        const char* meshOpenEnd = strchr(meshStart, '>');
        if (!meshOpenEnd) break;
        const char* meshEnd = strstr(meshOpenEnd, "</mesh>");
        if (!meshEnd) break;

        std::unordered_map<std::string, std::vector<XMFLOAT3>> posArrays;

        const char* srcPtr = meshOpenEnd;
        while (srcPtr < meshEnd) {
            const char* sTag = find_in_range(srcPtr, meshEnd, "<source");
            if (!sTag) break;

            const char* idAttr = find_in_range(sTag, meshEnd, "id=\"");
            if (!idAttr) {
                srcPtr = sTag + 7;
                continue;
            }
            idAttr += 4;
            const char* idEnd = (const char*)memchr(idAttr, '"', meshEnd - idAttr);
            if (!idEnd) {
                srcPtr = sTag + 7;
                continue;
            }
            std::string srcId(idAttr, idEnd - idAttr);

            const char* faTag = find_in_range(idEnd, meshEnd, "<float_array");
            if (faTag) {
                const char* faData = (const char*)memchr(faTag, '>', meshEnd - faTag);
                if (faData) {
                    ++faData;
                    const char* faEnd = find_in_range(faData, meshEnd, "</float_array>");
                    if (faEnd) {
                        std::vector<XMFLOAT3> positions;
                        positions.reserve(1024);
                        const char* cur = faData;
                        while (cur < faEnd) {
                            while (cur < faEnd && (*cur == ' ' || *cur == '\t' || *cur == '\r' || *cur == '\n'))
                                ++cur;
                            if (cur >= faEnd) break;
                            char* nxt = nullptr;
                            float x = strtof(cur, &nxt);
                            if (nxt == cur) break;
                            cur = nxt;
                            float y = strtof(cur, &nxt);
                            if (nxt == cur) break;
                            cur = nxt;
                            float z = strtof(cur, &nxt);
                            if (nxt == cur) break;
                            cur = nxt;
                            positions.emplace_back(x, z, -y);
                        }
                        posArrays[srcId] = std::move(positions);
                    }
                }
            }

            srcPtr = sTag + 7;
        }

        std::unordered_map<std::string, std::string> vertexToPos;
        const char* vTag = find_in_range(meshOpenEnd, meshEnd, "<vertices");
        if (vTag) {
            const char* vIdAttr = find_in_range(vTag, meshEnd, "id=\"");
            if (vIdAttr) {
                vIdAttr += 4;
                const char* vIdEnd = (const char*)memchr(vIdAttr, '"', meshEnd - vIdAttr);
                if (vIdEnd) {
                    std::string vId(vIdAttr, vIdEnd - vIdAttr);
                    const char* vClose = find_in_range(vIdEnd, meshEnd, "</vertices>");
                    if (vClose) {
                        const char* posInp = find_in_range(vIdEnd, vClose, "semantic=\"POSITION\"");
                        if (posInp) {
                            const char* sAttr = find_in_range(posInp, vClose, "source=\"#");
                            if (sAttr) {
                                sAttr += 9;
                                const char* sEnd = (const char*)memchr(sAttr, '"', vClose - sAttr);
                                if (sEnd) {
                                    vertexToPos[vId] = std::string(sAttr, sEnd - sAttr);
                                }
                            }
                        }
                    }
                }
            }
        }

        const char* primPtr = meshOpenEnd;
        while (primPtr < meshEnd) {
            const char* tTag = find_in_range(primPtr, meshEnd, "<triangles");
            const char* plTag = find_in_range(primPtr, meshEnd, "<polylist");
            const char* tag = nullptr;
            bool isTri = false;

            if (tTag && (!plTag || tTag < plTag)) {
                tag = tTag;
                isTri = true;
            } else if (plTag) {
                tag = plTag;
                isTri = false;
            } else {
                break;
            }

            const char* tagClose =
                isTri ? find_in_range(tag, meshEnd, "</triangles>") : find_in_range(tag, meshEnd, "</polylist>");
            if (!tagClose) break;

            int stride = 0;
            int vOffset = 0;
            std::string posSrcName;

            const char* inpPtr = tag;
            while (inpPtr < tagClose) {
                const char* inp = find_in_range(inpPtr, tagClose, "<input");
                if (!inp) break;
                const char* inpEnd = (const char*)memchr(inp, '>', tagClose - inp);
                if (!inpEnd) break;

                const char* offAttr = find_in_range(inp, inpEnd, "offset=\"");
                if (offAttr) {
                    int off = atoi(offAttr + 8);
                    if (off + 1 > stride) stride = off + 1;

                    const char* semAttr = find_in_range(inp, inpEnd, "semantic=\"");
                    if (semAttr) {
                        semAttr += 10;
                        if (strncmp(semAttr, "VERTEX", 6) == 0 || strncmp(semAttr, "POSITION", 8) == 0) {
                            vOffset = off;
                            const char* sAttr = find_in_range(inp, inpEnd, "source=\"#");
                            if (sAttr) {
                                sAttr += 9;
                                const char* sEnd = (const char*)memchr(sAttr, '"', inpEnd - sAttr);
                                if (sEnd) {
                                    std::string sName(sAttr, sEnd - sAttr);
                                    if (vertexToPos.count(sName)) {
                                        posSrcName = vertexToPos[sName];
                                    } else {
                                        posSrcName = sName;
                                    }
                                }
                            }
                        }
                    }
                }
                inpPtr = inpEnd + 1;
            }

            if (stride <= 0) stride = 1;

            const std::vector<XMFLOAT3>* pPositions = nullptr;
            if (!posSrcName.empty() && posArrays.count(posSrcName)) {
                pPositions = &posArrays[posSrcName];
            } else if (!posArrays.empty()) {
                pPositions = &posArrays.begin()->second;
            }

            if (pPositions && !pPositions->empty()) {
                const char* pTag = find_in_range(tag, tagClose, "<p>");
                if (pTag) {
                    pTag += 3;
                    const char* pEnd = find_in_range(pTag, tagClose, "</p>");
                    if (pEnd) {
                        std::vector<int> pNums;
                        pNums.reserve(1024);
                        const char* cur = pTag;
                        while (cur < pEnd) {
                            while (cur < pEnd && (*cur == ' ' || *cur == '\t' || *cur == '\r' || *cur == '\n'))
                                ++cur;
                            if (cur >= pEnd) break;
                            char* nxt = nullptr;
                            long val = strtol(cur, &nxt, 10);
                            if (nxt == cur) break;
                            cur = nxt;
                            pNums.push_back((int)val);
                        }

                        if (isTri) {
                            size_t triNum = pNums.size() / (stride * 3);
                            for (size_t t = 0; t < triNum; ++t) {
                                if (outMesh.indices.size() >= 750000) break; // 250k triangles max
                                uint32_t baseIdx = (uint32_t)outMesh.vertices.size();
                                for (int k = 0; k < 3; ++k) {
                                    int idxInP = (int)(t * stride * 3 + k * stride + vOffset);
                                    int vIdx = pNums[idxInP];
                                    if (vIdx >= 0 && vIdx < (int)pPositions->size()) {
                                        Vertex3D vert;
                                        // 180-deg horizontal flip (-x, y, -z)
                                        vert.pos = XMFLOAT3(-(*pPositions)[vIdx].x, (*pPositions)[vIdx].y,
                                                            -(*pPositions)[vIdx].z);
                                        vert.normal = XMFLOAT3(0, 1, 0);

                                        if (vert.pos.x < outMesh.bMin.x) outMesh.bMin.x = vert.pos.x;
                                        if (vert.pos.x > outMesh.bMax.x) outMesh.bMax.x = vert.pos.x;
                                        if (vert.pos.y < outMesh.bMin.y) outMesh.bMin.y = vert.pos.y;
                                        if (vert.pos.y > outMesh.bMax.y) outMesh.bMax.y = vert.pos.y;
                                        if (vert.pos.z < outMesh.bMin.z) outMesh.bMin.z = vert.pos.z;
                                        if (vert.pos.z > outMesh.bMax.z) outMesh.bMax.z = vert.pos.z;

                                        outMesh.vertices.push_back(vert);
                                        outMesh.indices.push_back(baseIdx + k);
                                    }
                                }
                            }
                        }
                    }
                }
            }

            primPtr = tagClose + (isTri ? 12 : 11);
        }

        p = meshEnd + 7;
    }

    if (!outMesh.vertices.empty()) {
        // Rotate 180 degrees horizontally (around Y axis)
        for (auto& v : outMesh.vertices) {
            v.pos.x = -v.pos.x;
            v.pos.z = -v.pos.z;
        }
        for (size_t i = 0; i + 2 < outMesh.indices.size(); i += 3) {
            uint32_t i0 = outMesh.indices[i];
            uint32_t i1 = outMesh.indices[i + 1];
            uint32_t i2 = outMesh.indices[i + 2];

            XMVECTOR p0 = XMLoadFloat3(&outMesh.vertices[i0].pos);
            XMVECTOR p1 = XMLoadFloat3(&outMesh.vertices[i1].pos);
            XMVECTOR p2 = XMLoadFloat3(&outMesh.vertices[i2].pos);

            XMVECTOR fn = XMVector3Normalize(XMVector3Cross(XMVectorSubtract(p1, p0), XMVectorSubtract(p2, p0)));
            if (XMVector3Equal(fn, XMVectorZero())) fn = XMVectorSet(0, 1, 0, 0);

            XMFLOAT3 norm;
            XMStoreFloat3(&norm, fn);
            outMesh.vertices[i0].normal = norm;
            outMesh.vertices[i1].normal = norm;
            outMesh.vertices[i2].normal = norm;
        }
    }

    return !outMesh.vertices.empty();
}

static bool LoadDaeFile(LPCWSTR path, MeshData& outMesh) {
    HANDLE hFile =
        CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return false;

    DWORD fSize = GetFileSize(hFile, nullptr);
    if (fSize == 0 || fSize == INVALID_FILE_SIZE) {
        CloseHandle(hFile);
        return false;
    }

    HANDLE hMap = CreateFileMappingW(hFile, nullptr, PAGE_READONLY, 0, 0, nullptr);
    if (!hMap) {
        CloseHandle(hFile);
        return false;
    }
    const char* pData = (const char*)MapViewOfFile(hMap, FILE_MAP_READ, 0, 0, 0);
    if (!pData) {
        CloseHandle(hMap);
        CloseHandle(hFile);
        return false;
    }

    bool ok = ParseDaeBuffer(pData, fSize, outMesh);

    UnmapViewOfFile(pData);
    CloseHandle(hMap);
    CloseHandle(hFile);
    return ok;
}

static bool LoadDaeStream(IStream* stream, MeshData& outMesh) {
    std::vector<uint8_t> buf;
    if (!ReadFullStream(stream, buf)) return false;
    return ParseDaeBuffer((const char*)buf.data(), buf.size(), outMesh);
}

HRESULT RenderDaeToBitmap(LPCWSTR filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    MeshData mesh;
    if (!LoadDaeFile(filePath, mesh)) return E_FAIL;
    return RenderMeshToBitmapInternal(mesh, width, height, outBitmap);
}

HRESULT RenderDaeStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    MeshData mesh;
    if (!LoadDaeStream(stream, mesh)) return E_FAIL;
    return RenderMeshToBitmapInternal(mesh, width, height, outBitmap);
}

HRESULT RenderDaeToWindow(LPCWSTR filePath, HWND hwnd) {
    MeshData mesh;
    if (!LoadDaeFile(filePath, mesh)) return E_FAIL;
    return RenderMeshToWindowInternal(mesh, hwnd);
}

HRESULT RenderDaeStreamToWindow(IStream* stream, HWND hwnd) {
    MeshData mesh;
    if (!LoadDaeStream(stream, mesh)) return E_FAIL;
    return RenderMeshToWindowInternal(mesh, hwnd);
}

HRESULT RenderGltfToBitmap(LPCWSTR filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    MeshData mesh;
    if (!LoadGltfFile(filePath, mesh)) return E_FAIL;
    return RenderMeshToBitmapInternal(mesh, width, height, outBitmap);
}

HRESULT RenderGltfStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    MeshData mesh;
    if (!LoadGltfStream(stream, mesh)) return E_FAIL;
    return RenderMeshToBitmapInternal(mesh, width, height, outBitmap);
}

HRESULT RenderGltfToWindow(LPCWSTR filePath, HWND hwnd) {
    MeshData mesh;
    if (!LoadGltfFile(filePath, mesh)) return E_FAIL;
    return RenderMeshToWindowInternal(mesh, hwnd);
}

HRESULT RenderGltfStreamToWindow(IStream* stream, HWND hwnd) {
    MeshData mesh;
    if (!LoadGltfStream(stream, mesh)) return E_FAIL;
    return RenderMeshToWindowInternal(mesh, hwnd);
}

HRESULT RenderUsdzToBitmap(LPCWSTR filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    MeshData mesh;
    if (!LoadUsdzFile(filePath, mesh)) return E_FAIL;
    return RenderMeshToBitmapInternal(mesh, width, height, outBitmap);
}

HRESULT RenderUsdzStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    MeshData mesh;
    if (!LoadUsdzStream(stream, mesh)) return E_FAIL;
    return RenderMeshToBitmapInternal(mesh, width, height, outBitmap);
}

HRESULT RenderUsdzToWindow(LPCWSTR filePath, HWND hwnd) {
    MeshData mesh;
    if (!LoadUsdzFile(filePath, mesh)) return E_FAIL;
    return RenderMeshToWindowInternal(mesh, hwnd);
}

HRESULT RenderUsdzStreamToWindow(IStream* stream, HWND hwnd) {
    MeshData mesh;
    if (!LoadUsdzStream(stream, mesh)) return E_FAIL;
    return RenderMeshToWindowInternal(mesh, hwnd);
}

HRESULT RenderUsdToBitmap(LPCWSTR filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    MeshData mesh;
    if (!LoadUsdFile(filePath, mesh)) return E_FAIL;
    return RenderMeshToBitmapInternal(mesh, width, height, outBitmap);
}

HRESULT RenderUsdStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    MeshData mesh;
    if (!LoadUsdStream(stream, mesh)) return E_FAIL;
    return RenderMeshToBitmapInternal(mesh, width, height, outBitmap);
}

HRESULT RenderUsdToWindow(LPCWSTR filePath, HWND hwnd) {
    MeshData mesh;
    if (!LoadUsdFile(filePath, mesh)) return E_FAIL;
    return RenderMeshToWindowInternal(mesh, hwnd);
}

HRESULT RenderUsdStreamToWindow(IStream* stream, HWND hwnd) {
    MeshData mesh;
    if (!LoadUsdStream(stream, mesh)) return E_FAIL;
    return RenderMeshToWindowInternal(mesh, hwnd);
}

static bool ParseThreeDsBuffer(const uint8_t* data, size_t size, MeshData& outMesh) {
    if (!data || size < 16) return false;

    uint16_t mainId = *(const uint16_t*)data;
    if (mainId != 0x4D4D) return false;

    auto parseChunks = [&](auto& self, size_t offset, size_t end, uint32_t currentBaseVertex) -> void {
        while (offset + 6 <= end) {
            uint16_t chunkId = *(const uint16_t*)(data + offset);
            uint32_t chunkLen = *(const uint32_t*)(data + offset + 2);
            if (chunkLen < 6 || offset + chunkLen > end) break;

            size_t chunkEnd = offset + chunkLen;
            size_t payloadStart = offset + 6;

            if (chunkId == 0x4D4D || chunkId == 0x3D3D || chunkId == 0x4100) {
                self(self, payloadStart, chunkEnd, (uint32_t)outMesh.vertices.size());
            } else if (chunkId == 0x4000) {
                size_t nulPos = payloadStart;
                while (nulPos < chunkEnd && data[nulPos] != 0)
                    ++nulPos;
                if (nulPos < chunkEnd) {
                    self(self, nulPos + 1, chunkEnd, (uint32_t)outMesh.vertices.size());
                }
            } else if (chunkId == 0x4110) {
                if (payloadStart + 2 <= chunkEnd) {
                    uint16_t vcount = *(const uint16_t*)(data + payloadStart);
                    size_t ptr = payloadStart + 2;
                    for (uint16_t i = 0; i < vcount && ptr + 12 <= chunkEnd; ++i, ptr += 12) {
                        float x = *(const float*)(data + ptr);
                        float y = *(const float*)(data + ptr + 4);
                        float z = *(const float*)(data + ptr + 8);

                        Vertex3D vert{};
                        vert.pos = DirectX::XMFLOAT3(x, z, -y);
                        vert.normal = DirectX::XMFLOAT3(0, 1, 0);

                        if (vert.pos.x < outMesh.bMin.x) outMesh.bMin.x = vert.pos.x;
                        if (vert.pos.x > outMesh.bMax.x) outMesh.bMax.x = vert.pos.x;
                        if (vert.pos.y < outMesh.bMin.y) outMesh.bMin.y = vert.pos.y;
                        if (vert.pos.y > outMesh.bMax.y) outMesh.bMax.y = vert.pos.y;
                        if (vert.pos.z < outMesh.bMin.z) outMesh.bMin.z = vert.pos.z;
                        if (vert.pos.z > outMesh.bMax.z) outMesh.bMax.z = vert.pos.z;

                        outMesh.vertices.push_back(vert);
                    }
                }
            } else if (chunkId == 0x4120) {
                if (payloadStart + 2 <= chunkEnd) {
                    uint16_t fcount = *(const uint16_t*)(data + payloadStart);
                    size_t ptr = payloadStart + 2;
                    for (uint16_t i = 0; i < fcount && ptr + 8 <= chunkEnd; ++i, ptr += 8) {
                        uint16_t a = *(const uint16_t*)(data + ptr);
                        uint16_t b = *(const uint16_t*)(data + ptr + 2);
                        uint16_t c = *(const uint16_t*)(data + ptr + 4);

                        outMesh.indices.push_back(currentBaseVertex + a);
                        outMesh.indices.push_back(currentBaseVertex + c);
                        outMesh.indices.push_back(currentBaseVertex + b);
                    }
                    if (ptr < chunkEnd) {
                        self(self, ptr, chunkEnd, currentBaseVertex);
                    }
                }
            }

            offset = chunkEnd;
        }
    };

    parseChunks(parseChunks, 0, size, 0);

    if (outMesh.vertices.empty() || outMesh.indices.empty()) return false;

    GenerateMeshNormals(outMesh);
    return true;
}

static bool LoadThreeDsFile(LPCWSTR path, MeshData& outMesh) {
    if (!path || !*path) return false;
    HANDLE hFile =
        CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return false;

    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(hFile, &sz) || sz.QuadPart == 0 || sz.QuadPart > 250 * 1024 * 1024) {
        CloseHandle(hFile);
        return false;
    }

    std::vector<uint8_t> buf((size_t)sz.QuadPart);
    DWORD read = 0;
    BOOL bRead = ReadFile(hFile, buf.data(), (DWORD)buf.size(), &read, nullptr);
    CloseHandle(hFile);
    if (!bRead || read == 0) return false;

    return ParseThreeDsBuffer(buf.data(), read, outMesh);
}

static bool LoadThreeDsStream(IStream* stream, MeshData& outMesh) {
    if (!stream) return false;
    STATSTG stat{};
    if (FAILED(stream->Stat(&stat, STATFLAG_NONAME))) return false;
    size_t sz = (size_t)stat.cbSize.QuadPart;
    if (sz == 0 || sz > 250 * 1024 * 1024) return false;

    std::vector<uint8_t> buf(sz);
    LARGE_INTEGER zero{};
    stream->Seek(zero, STREAM_SEEK_SET, nullptr);

    size_t totalRead = 0;
    while (totalRead < sz) {
        ULONG read = 0;
        HRESULT hr = stream->Read(buf.data() + totalRead, (ULONG)(sz - totalRead), &read);
        if (FAILED(hr) || read == 0) break;
        totalRead += read;
    }
    if (totalRead == 0) return false;

    return ParseThreeDsBuffer(buf.data(), totalRead, outMesh);
}

HRESULT RenderThreeDsToBitmap(LPCWSTR filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    MeshData mesh;
    if (!LoadThreeDsFile(filePath, mesh)) return E_FAIL;
    return RenderMeshToBitmapInternal(mesh, width, height, outBitmap);
}

HRESULT RenderThreeDsStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    MeshData mesh;
    if (!LoadThreeDsStream(stream, mesh)) return E_FAIL;
    return RenderMeshToBitmapInternal(mesh, width, height, outBitmap);
}

HRESULT RenderThreeDsToWindow(LPCWSTR filePath, HWND hwnd) {
    MeshData mesh;
    if (!LoadThreeDsFile(filePath, mesh)) return E_FAIL;
    return RenderMeshToWindowInternal(mesh, hwnd);
}

HRESULT RenderThreeDsStreamToWindow(IStream* stream, HWND hwnd) {
    MeshData mesh;
    if (!LoadThreeDsStream(stream, mesh)) return E_FAIL;
    return RenderMeshToWindowInternal(mesh, hwnd);
}
