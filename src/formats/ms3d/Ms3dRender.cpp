// SPDX-License-Identifier: MIT
// Ms3dRender.cpp: ShellThumbs thumbnail and preview renderer for ms3d formats.
#include "Ms3dRender.h"
#include "../model3d/Model3DRender.h"
#include "../../common/ZipExtractor.h"
#include <vector>
#include <algorithm>

namespace {

#pragma pack(push, 1)
struct Ms3dHeader {
    char id[10];     // "MS3D000000"
    int32_t version; // 3 or 4
};
struct Ms3dVertexRaw {
    uint8_t flags;
    float vertex[3];
    int8_t boneId;
    uint8_t refCount;
};
struct Ms3dTriangleRaw {
    uint16_t flags;
    uint16_t vertexIndices[3];
    float vertexNormals[3][3];
    float s[3];
    float t[3];
    uint8_t smoothingGroup;
    uint8_t groupIndex;
};
#pragma pack(pop)

bool ParseMs3d(const uint8_t* data, size_t size, MeshData& outMesh) {
    if (!data || size < sizeof(Ms3dHeader) + 2) return false;
    const Ms3dHeader* hdr = (const Ms3dHeader*)data;
    if (memcmp(hdr->id, "MS3D000000", 10) != 0) return false;
    if (hdr->version != 3 && hdr->version != 4) return false;

    size_t offset = sizeof(Ms3dHeader);
    if (offset + 2 > size) return false;
    uint16_t numVertices = *(const uint16_t*)(data + offset);
    offset += 2;

    size_t vertSize = numVertices * sizeof(Ms3dVertexRaw);
    if (offset + vertSize + 2 > size) return false;
    const Ms3dVertexRaw* verts = (const Ms3dVertexRaw*)(data + offset);
    offset += vertSize;

    uint16_t numTriangles = *(const uint16_t*)(data + offset);
    offset += 2;
    size_t triSize = numTriangles * sizeof(Ms3dTriangleRaw);
    if (offset + triSize > size) return false;
    const Ms3dTriangleRaw* tris = (const Ms3dTriangleRaw*)(data + offset);

    outMesh.vertices.clear();
    outMesh.indices.clear();
    outMesh.vertices.reserve(numVertices);
    outMesh.indices.reserve(numTriangles * 3);

    for (uint16_t i = 0; i < numVertices; ++i) {
        float x = verts[i].vertex[0];
        float y = verts[i].vertex[1];
        float z = verts[i].vertex[2];

        outMesh.bMin.x = (std::min)(outMesh.bMin.x, x);
        outMesh.bMax.x = (std::max)(outMesh.bMax.x, x);
        outMesh.bMin.y = (std::min)(outMesh.bMin.y, y);
        outMesh.bMax.y = (std::max)(outMesh.bMax.y, y);
        outMesh.bMin.z = (std::min)(outMesh.bMin.z, z);
        outMesh.bMax.z = (std::max)(outMesh.bMax.z, z);

        outMesh.vertices.push_back({{x, y, z}, {0, 1, 0}});
    }

    for (uint16_t i = 0; i < numTriangles; ++i) {
        uint16_t i0 = tris[i].vertexIndices[0];
        uint16_t i1 = tris[i].vertexIndices[1];
        uint16_t i2 = tris[i].vertexIndices[2];
        if (i0 < numVertices && i1 < numVertices && i2 < numVertices) {
            outMesh.indices.push_back(i0);
            outMesh.indices.push_back(i1);
            outMesh.indices.push_back(i2);
        }
    }

    if (outMesh.vertices.empty() || outMesh.indices.empty()) return false;
    GenerateMeshNormals(outMesh);
    return true;
}

} // namespace

HRESULT RenderMs3dStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!stream || !outBitmap) return E_INVALIDARG;
    std::vector<uint8_t> buf;
    if (!ShellThumbs::ReadSourceBytes(nullptr, stream, buf)) return E_FAIL;
    MeshData mesh;
    if (!ParseMs3d(buf.data(), buf.size(), mesh)) return E_FAIL;
    return RenderMeshDataToBitmap(mesh, width, height, outBitmap);
}

HRESULT RenderMs3dToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!filePath || !outBitmap) return E_INVALIDARG;
    std::vector<uint8_t> buf;
    if (!ShellThumbs::ReadSourceBytes(filePath, nullptr, buf)) return E_FAIL;
    MeshData mesh;
    if (!ParseMs3d(buf.data(), buf.size(), mesh)) return E_FAIL;
    return RenderMeshDataToBitmap(mesh, width, height, outBitmap);
}

HRESULT RenderMs3dStreamToWindow(IStream* stream, HWND hwnd) {
    if (!stream || !IsWindow(hwnd)) return E_INVALIDARG;
    std::vector<uint8_t> buf;
    if (!ShellThumbs::ReadSourceBytes(nullptr, stream, buf)) return E_FAIL;
    MeshData mesh;
    if (!ParseMs3d(buf.data(), buf.size(), mesh)) return E_FAIL;
    return RenderMeshDataToWindow(mesh, hwnd);
}

HRESULT RenderMs3dToWindow(const wchar_t* filePath, HWND hwnd) {
    if (!filePath || !IsWindow(hwnd)) return E_INVALIDARG;
    std::vector<uint8_t> buf;
    if (!ShellThumbs::ReadSourceBytes(filePath, nullptr, buf)) return E_FAIL;
    MeshData mesh;
    if (!ParseMs3d(buf.data(), buf.size(), mesh)) return E_FAIL;
    return RenderMeshDataToWindow(mesh, hwnd);
}
