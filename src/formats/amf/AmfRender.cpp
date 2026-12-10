// SPDX-License-Identifier: MIT
// AmfRender.cpp: ShellThumbs thumbnail and preview renderer for amf formats.
#include "AmfRender.h"
#include "../model3d/Model3DRender.h"
#include "../../common/ZipExtractor.h"
#include <vector>
#include <string>
#include <algorithm>

namespace {

bool ParseAmf(const char* data, size_t size, MeshData& outMesh) {
    if (!data || size < 20) return false;
    std::string text(data, size);

    size_t objPos = 0;
    while ((objPos = text.find("<object", objPos)) != std::string::npos) {
        size_t objEnd = text.find("</object>", objPos);
        if (objEnd == std::string::npos) objEnd = text.length();

        uint32_t baseVertexIdx = (uint32_t)outMesh.vertices.size();

        size_t vertBlock = text.find("<vertices>", objPos);
        if (vertBlock != std::string::npos && vertBlock < objEnd) {
            size_t vertEnd = text.find("</vertices>", vertBlock);
            if (vertEnd == std::string::npos || vertEnd > objEnd) vertEnd = objEnd;

            size_t p = vertBlock;
            while ((p = text.find("<coordinates>", p)) != std::string::npos && p < vertEnd) {
                size_t cEnd = text.find("</coordinates>", p);
                if (cEnd == std::string::npos || cEnd > vertEnd) break;

                auto extractCoord = [&](const std::string& tag) -> float {
                    std::string openT = "<" + tag + ">";
                    std::string closeT = "</" + tag + ">";
                    size_t s = text.find(openT, p);
                    if (s != std::string::npos && s < cEnd) {
                        size_t e = text.find(closeT, s);
                        if (e != std::string::npos && e <= cEnd) {
                            return (float)atof(text.substr(s + openT.length(), e - s - openT.length()).c_str());
                        }
                    }
                    return 0.0f;
                };

                float x = extractCoord("x");
                float y = extractCoord("y");
                float z = extractCoord("z");

                outMesh.bMin.x = (std::min)(outMesh.bMin.x, x);
                outMesh.bMax.x = (std::max)(outMesh.bMax.x, x);
                outMesh.bMin.y = (std::min)(outMesh.bMin.y, y);
                outMesh.bMax.y = (std::max)(outMesh.bMax.y, y);
                outMesh.bMin.z = (std::min)(outMesh.bMin.z, z);
                outMesh.bMax.z = (std::max)(outMesh.bMax.z, z);

                outMesh.vertices.push_back({{x, y, z}, {0, 1, 0}});
                p = cEnd + 14;
            }
        }

        size_t volPos = objPos;
        while ((volPos = text.find("<volume", volPos)) != std::string::npos && volPos < objEnd) {
            size_t volEnd = text.find("</volume>", volPos);
            if (volEnd == std::string::npos || volEnd > objEnd) volEnd = objEnd;

            size_t p = volPos;
            while ((p = text.find("<triangle>", p)) != std::string::npos && p < volEnd) {
                size_t tEnd = text.find("</triangle>", p);
                if (tEnd == std::string::npos || tEnd > volEnd) break;

                auto extractIdx = [&](const std::string& tag) -> int {
                    std::string openT = "<" + tag + ">";
                    std::string closeT = "</" + tag + ">";
                    size_t s = text.find(openT, p);
                    if (s != std::string::npos && s < tEnd) {
                        size_t e = text.find(closeT, s);
                        if (e != std::string::npos && e <= tEnd) {
                            return atoi(text.substr(s + openT.length(), e - s - openT.length()).c_str());
                        }
                    }
                    return -1;
                };

                int v1 = extractIdx("v1");
                int v2 = extractIdx("v2");
                int v3 = extractIdx("v3");

                if (v1 >= 0 && v2 >= 0 && v3 >= 0) {
                    uint32_t g1 = baseVertexIdx + (uint32_t)v1;
                    uint32_t g2 = baseVertexIdx + (uint32_t)v2;
                    uint32_t g3 = baseVertexIdx + (uint32_t)v3;
                    if (g1 < outMesh.vertices.size() && g2 < outMesh.vertices.size() && g3 < outMesh.vertices.size()) {
                        outMesh.indices.push_back(g1);
                        outMesh.indices.push_back(g2);
                        outMesh.indices.push_back(g3);
                    }
                }
                p = tEnd + 11;
            }
            volPos = volEnd + 9;
        }

        objPos = objEnd + 9;
    }

    if (outMesh.vertices.empty() || outMesh.indices.empty()) return false;
    GenerateMeshNormals(outMesh);
    return true;
}

} // namespace

HRESULT RenderAmfStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!stream || !outBitmap) return E_INVALIDARG;
    std::vector<uint8_t> buf;
    if (!ShellThumbs::ReadSourceBytes(nullptr, stream, buf)) return E_FAIL;
    MeshData mesh;
    if (!ParseAmf((const char*)buf.data(), buf.size(), mesh)) return E_FAIL;
    return RenderMeshDataToBitmap(mesh, width, height, outBitmap);
}

HRESULT RenderAmfToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!filePath || !outBitmap) return E_INVALIDARG;
    std::vector<uint8_t> buf;
    if (!ShellThumbs::ReadSourceBytes(filePath, nullptr, buf)) return E_FAIL;
    MeshData mesh;
    if (!ParseAmf((const char*)buf.data(), buf.size(), mesh)) return E_FAIL;
    return RenderMeshDataToBitmap(mesh, width, height, outBitmap);
}

HRESULT RenderAmfStreamToWindow(IStream* stream, HWND hwnd) {
    if (!stream || !IsWindow(hwnd)) return E_INVALIDARG;
    std::vector<uint8_t> buf;
    if (!ShellThumbs::ReadSourceBytes(nullptr, stream, buf)) return E_FAIL;
    MeshData mesh;
    if (!ParseAmf((const char*)buf.data(), buf.size(), mesh)) return E_FAIL;
    return RenderMeshDataToWindow(mesh, hwnd);
}

HRESULT RenderAmfToWindow(const wchar_t* filePath, HWND hwnd) {
    if (!filePath || !IsWindow(hwnd)) return E_INVALIDARG;
    std::vector<uint8_t> buf;
    if (!ShellThumbs::ReadSourceBytes(filePath, nullptr, buf)) return E_FAIL;
    MeshData mesh;
    if (!ParseAmf((const char*)buf.data(), buf.size(), mesh)) return E_FAIL;
    return RenderMeshDataToWindow(mesh, hwnd);
}
