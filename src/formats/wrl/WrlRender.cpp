// SPDX-License-Identifier: MIT
// WrlRender.cpp: ShellThumbs thumbnail and preview renderer for wrl formats.
#include "WrlRender.h"
#include "../model3d/Model3DRender.h"
#include "../../common/ZipExtractor.h"
#include <DirectXMath.h>
#include <vector>
#include <string>
#include <sstream>
#include <algorithm>
#include <cctype>
#include <cmath>

namespace {

using namespace DirectX;

static void AppendTransformedTriMesh(MeshData& outMesh, const std::vector<XMFLOAT3>& pts,
                                     const std::vector<uint32_t>& tris, const XMMATRIX& xform) {
    uint32_t base = (uint32_t)outMesh.vertices.size();
    for (const auto& p : pts) {
        XMVECTOR v = XMVector3TransformCoord(XMLoadFloat3(&p), xform);
        XMFLOAT3 tp;
        XMStoreFloat3(&tp, v);
        outMesh.bMin.x = (std::min)(outMesh.bMin.x, tp.x);
        outMesh.bMax.x = (std::max)(outMesh.bMax.x, tp.x);
        outMesh.bMin.y = (std::min)(outMesh.bMin.y, tp.y);
        outMesh.bMax.y = (std::max)(outMesh.bMax.y, tp.y);
        outMesh.bMin.z = (std::min)(outMesh.bMin.z, tp.z);
        outMesh.bMax.z = (std::max)(outMesh.bMax.z, tp.z);
        outMesh.vertices.push_back({tp, {0, 1, 0}});
    }
    for (uint32_t idx : tris) {
        outMesh.indices.push_back(base + idx);
    }
}

static void AddBox(MeshData& outMesh, float sx, float sy, float sz, const XMMATRIX& xform) {
    float hx = sx * 0.5f, hy = sy * 0.5f, hz = sz * 0.5f;
    std::vector<XMFLOAT3> pts = {{-hx, -hy, -hz}, {hx, -hy, -hz}, {hx, hy, -hz}, {-hx, hy, -hz},
                                 {-hx, -hy, hz},  {hx, -hy, hz},  {hx, hy, hz},  {-hx, hy, hz}};
    std::vector<uint32_t> tris = {0, 2, 1, 0, 3, 2, 4, 5, 6, 4, 6, 7, 0, 1, 5, 0, 5, 4,
                                  2, 3, 7, 2, 7, 6, 0, 4, 7, 0, 7, 3, 1, 2, 6, 1, 6, 5};
    AppendTransformedTriMesh(outMesh, pts, tris, xform);
}

static void AddSphere(MeshData& outMesh, float r, const XMMATRIX& xform) {
    const int stacks = 12, slices = 18;
    std::vector<XMFLOAT3> pts;
    std::vector<uint32_t> tris;
    for (int i = 0; i <= stacks; ++i) {
        float phi = XM_PI * i / stacks;
        for (int j = 0; j <= slices; ++j) {
            float theta = XM_2PI * j / slices;
            pts.push_back({r * sinf(phi) * cosf(theta), r * cosf(phi), r * sinf(phi) * sinf(theta)});
        }
    }
    for (int i = 0; i < stacks; ++i) {
        for (int j = 0; j < slices; ++j) {
            uint32_t a = i * (slices + 1) + j;
            uint32_t b = a + slices + 1;
            tris.push_back(a);
            tris.push_back(b);
            tris.push_back(a + 1);
            tris.push_back(a + 1);
            tris.push_back(b);
            tris.push_back(b + 1);
        }
    }
    AppendTransformedTriMesh(outMesh, pts, tris, xform);
}

static void AddCylinderOrCone(MeshData& outMesh, float rBottom, float rTop, float height, const XMMATRIX& xform) {
    const int segs = 20;
    float hy = height * 0.5f;
    std::vector<XMFLOAT3> pts;
    std::vector<uint32_t> tris;
    pts.push_back({0, -hy, 0}); // 0: bottom center
    pts.push_back({0, hy, 0});  // 1: top center
    for (int i = 0; i < segs; ++i) {
        float a = XM_2PI * i / segs;
        pts.push_back({rBottom * cosf(a), -hy, rBottom * sinf(a)});
        pts.push_back({rTop * cosf(a), hy, rTop * sinf(a)});
    }
    for (int i = 0; i < segs; ++i) {
        int i2 = (i + 1) % segs;
        uint32_t b0 = 2 + i * 2, t0 = b0 + 1;
        uint32_t b1 = 2 + i2 * 2, t1 = b1 + 1;
        tris.push_back(0);
        tris.push_back(b0);
        tris.push_back(b1);
        tris.push_back(1);
        tris.push_back(t1);
        tris.push_back(t0);
        tris.push_back(b0);
        tris.push_back(t0);
        tris.push_back(t1);
        tris.push_back(b0);
        tris.push_back(t1);
        tris.push_back(b1);
    }
    AppendTransformedTriMesh(outMesh, pts, tris, xform);
}

static size_t FindMatchingBrace(const std::string& s, size_t openPos) {
    int depth = 0;
    for (size_t i = openPos; i < s.size(); ++i) {
        if (s[i] == '{')
            ++depth;
        else if (s[i] == '}' && --depth == 0)
            return i;
    }
    return std::string::npos;
}

static void ParseWrlBlock(const std::string& text, size_t start, size_t end, const XMMATRIX& parentXform,
                          MeshData& outMesh) {
    size_t pos = start;
    while (pos < end) {
        // Skip whitespace and comments
        while (pos < end && (std::isspace((unsigned char)text[pos]) || text[pos] == ','))
            ++pos;
        if (pos < end && text[pos] == '#') {
            while (pos < end && text[pos] != '\n')
                ++pos;
            continue;
        }
        if (pos >= end) break;

        if (text.compare(pos, 9, "Transform") == 0 && (pos + 9 >= end || !std::isalnum((unsigned char)text[pos + 9]))) {
            size_t brace = text.find('{', pos + 9);
            if (brace == std::string::npos || brace >= end) break;
            size_t close = FindMatchingBrace(text, brace);
            if (close == std::string::npos || close > end) break;

            // Parse translation, rotation, scale before "children" (or anywhere in this Transform's header)
            size_t childrenKw = text.find("children", brace);
            size_t hdrEnd = (childrenKw != std::string::npos && childrenKw < close) ? childrenKw : close;
            std::string hdr = text.substr(brace + 1, hdrEnd - brace - 1);

            XMFLOAT3 tr{0, 0, 0}, sc{1, 1, 1};
            XMFLOAT4 rot{0, 1, 0, 0};
            auto readFloats = [&](const char* kw, float* dst, int count) {
                size_t k = hdr.find(kw);
                if (k != std::string::npos) {
                    std::istringstream iss(hdr.substr(k + strlen(kw)));
                    for (int i = 0; i < count; ++i)
                        iss >> dst[i];
                }
            };
            readFloats("translation", &tr.x, 3);
            readFloats("rotation", &rot.x, 4);
            readFloats("scale", &sc.x, 3);

            XMMATRIX S = XMMatrixScaling(sc.x, sc.y, sc.z);
            XMMATRIX R = (fabsf(rot.w) > 1e-6f && (rot.x * rot.x + rot.y * rot.y + rot.z * rot.z) > 1e-6f)
                             ? XMMatrixRotationAxis(XMVectorSet(rot.x, rot.y, rot.z, 0.0f), rot.w)
                             : XMMatrixIdentity();
            XMMATRIX T = XMMatrixTranslation(tr.x, tr.y, tr.z);
            XMMATRIX localXform = S * R * T * parentXform;

            ParseWrlBlock(text, brace + 1, close, localXform, outMesh);
            pos = close + 1;
            continue;
        }

        if (text.compare(pos, 3, "Box") == 0 && (pos + 3 >= end || !std::isalnum((unsigned char)text[pos + 3]))) {
            size_t brace = text.find('{', pos + 3);
            if (brace != std::string::npos && brace < end) {
                size_t close = FindMatchingBrace(text, brace);
                if (close != std::string::npos && close <= end) {
                    float sx = 2, sy = 2, sz = 2;
                    std::string body = text.substr(brace + 1, close - brace - 1);
                    size_t k = body.find("size");
                    if (k != std::string::npos) {
                        std::istringstream iss(body.substr(k + 4));
                        iss >> sx >> sy >> sz;
                    }
                    AddBox(outMesh, sx, sy, sz, parentXform);
                    pos = close + 1;
                    continue;
                }
            }
        }

        if (text.compare(pos, 6, "Sphere") == 0 && (pos + 6 >= end || !std::isalnum((unsigned char)text[pos + 6]))) {
            size_t brace = text.find('{', pos + 6);
            if (brace != std::string::npos && brace < end) {
                size_t close = FindMatchingBrace(text, brace);
                if (close != std::string::npos && close <= end) {
                    float r = 1.0f;
                    std::string body = text.substr(brace + 1, close - brace - 1);
                    size_t k = body.find("radius");
                    if (k != std::string::npos) {
                        std::istringstream iss(body.substr(k + 6));
                        iss >> r;
                    }
                    AddSphere(outMesh, r, parentXform);
                    pos = close + 1;
                    continue;
                }
            }
        }

        if (text.compare(pos, 8, "Cylinder") == 0 && (pos + 8 >= end || !std::isalnum((unsigned char)text[pos + 8]))) {
            size_t brace = text.find('{', pos + 8);
            if (brace != std::string::npos && brace < end) {
                size_t close = FindMatchingBrace(text, brace);
                if (close != std::string::npos && close <= end) {
                    float r = 1.0f, h = 2.0f;
                    std::string body = text.substr(brace + 1, close - brace - 1);
                    size_t kr = body.find("radius");
                    if (kr != std::string::npos) {
                        std::istringstream iss(body.substr(kr + 6));
                        iss >> r;
                    }
                    size_t kh = body.find("height");
                    if (kh != std::string::npos) {
                        std::istringstream iss(body.substr(kh + 6));
                        iss >> h;
                    }
                    AddCylinderOrCone(outMesh, r, r, h, parentXform);
                    pos = close + 1;
                    continue;
                }
            }
        }

        if (text.compare(pos, 4, "Cone") == 0 && (pos + 4 >= end || !std::isalnum((unsigned char)text[pos + 4]))) {
            size_t brace = text.find('{', pos + 4);
            if (brace != std::string::npos && brace < end) {
                size_t close = FindMatchingBrace(text, brace);
                if (close != std::string::npos && close <= end) {
                    float r = 1.0f, h = 2.0f;
                    std::string body = text.substr(brace + 1, close - brace - 1);
                    size_t kr = body.find("bottomRadius");
                    if (kr != std::string::npos) {
                        std::istringstream iss(body.substr(kr + 12));
                        iss >> r;
                    }
                    size_t kh = body.find("height");
                    if (kh != std::string::npos) {
                        std::istringstream iss(body.substr(kh + 6));
                        iss >> h;
                    }
                    AddCylinderOrCone(outMesh, r, 0.0f, h, parentXform);
                    pos = close + 1;
                    continue;
                }
            }
        }

        ++pos;
    }
}

bool ParseWrl(const char* data, size_t size, MeshData& outMesh) {
    if (!data || size < 10) return false;
    std::string text(data, size);

    // 1. Parse VRML 2.0 Transform + primitive geometry (Box, Sphere, Cylinder, Cone)
    ParseWrlBlock(text, 0, text.size(), XMMatrixIdentity(), outMesh);

    // 2. Also parse any IndexedFaceSet blocks

    size_t ifsPos = 0;
    while ((ifsPos = text.find("IndexedFaceSet", ifsPos)) != std::string::npos) {
        size_t nextIfs = text.find("IndexedFaceSet", ifsPos + 14);
        if (nextIfs == std::string::npos) nextIfs = text.length();

        // Find point [ ... ] within this IndexedFaceSet (before next IndexedFaceSet)
        size_t ptKw = text.find("point", ifsPos);
        if (ptKw != std::string::npos && ptKw < nextIfs) {
            size_t openBracket = text.find('[', ptKw);
            size_t closeBracket = (openBracket != std::string::npos) ? text.find(']', openBracket) : std::string::npos;
            if (openBracket != std::string::npos && closeBracket != std::string::npos && closeBracket < nextIfs) {
                uint32_t baseIdx = (uint32_t)outMesh.vertices.size();

                std::string ptBlock = text.substr(openBracket + 1, closeBracket - openBracket - 1);
                std::replace(ptBlock.begin(), ptBlock.end(), ',', ' ');
                std::istringstream ptIss(ptBlock);

                float x, y, z;
                while (ptIss >> x >> y >> z) {
                    outMesh.bMin.x = (std::min)(outMesh.bMin.x, x);
                    outMesh.bMax.x = (std::max)(outMesh.bMax.x, x);
                    outMesh.bMin.y = (std::min)(outMesh.bMin.y, y);
                    outMesh.bMax.y = (std::max)(outMesh.bMax.y, y);
                    outMesh.bMin.z = (std::min)(outMesh.bMin.z, z);
                    outMesh.bMax.z = (std::max)(outMesh.bMax.z, z);
                    outMesh.vertices.push_back({{x, y, z}, {0, 1, 0}});
                }

                // Find coordIndex [ ... ] within this IndexedFaceSet block
                size_t coordIdxPos = text.find("coordIndex", ifsPos);
                if (coordIdxPos != std::string::npos && coordIdxPos < nextIfs) {
                    size_t cOpen = text.find('[', coordIdxPos);
                    size_t cClose = (cOpen != std::string::npos) ? text.find(']', cOpen) : std::string::npos;
                    if (cOpen != std::string::npos && cClose != std::string::npos && cClose <= nextIfs) {
                        std::string idxBlock = text.substr(cOpen + 1, cClose - cOpen - 1);
                        std::replace(idxBlock.begin(), idxBlock.end(), ',', ' ');
                        std::istringstream idxIss(idxBlock);

                        std::vector<int> polygon;
                        int idxVal;
                        while (idxIss >> idxVal) {
                            if (idxVal == -1) {
                                if (polygon.size() >= 3) {
                                    for (size_t k = 1; k + 1 < polygon.size(); ++k) {
                                        outMesh.indices.push_back(baseIdx + polygon[0]);
                                        outMesh.indices.push_back(baseIdx + polygon[k]);
                                        outMesh.indices.push_back(baseIdx + polygon[k + 1]);
                                    }
                                }
                                polygon.clear();
                            } else if (idxVal >= 0 && (size_t)(baseIdx + idxVal) < outMesh.vertices.size()) {
                                polygon.push_back(idxVal);
                            }
                        }
                        if (polygon.size() >= 3) {
                            for (size_t k = 1; k + 1 < polygon.size(); ++k) {
                                outMesh.indices.push_back(baseIdx + polygon[0]);
                                outMesh.indices.push_back(baseIdx + polygon[k]);
                                outMesh.indices.push_back(baseIdx + polygon[k + 1]);
                            }
                        }
                    }
                }
            }
        }

        ifsPos = nextIfs;
    }

    if (outMesh.vertices.empty() || outMesh.indices.empty()) return false;
    GenerateMeshNormals(outMesh);
    return true;
}

} // namespace

HRESULT RenderWrlStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!stream || !outBitmap) return E_INVALIDARG;
    std::vector<uint8_t> buf;
    if (!ShellThumbs::ReadSourceBytes(nullptr, stream, buf)) return E_FAIL;
    MeshData mesh;
    if (!ParseWrl((const char*)buf.data(), buf.size(), mesh)) return E_FAIL;
    return RenderMeshDataToBitmap(mesh, width, height, outBitmap);
}

HRESULT RenderWrlToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!filePath || !outBitmap) return E_INVALIDARG;
    std::vector<uint8_t> buf;
    if (!ShellThumbs::ReadSourceBytes(filePath, nullptr, buf)) return E_FAIL;
    MeshData mesh;
    if (!ParseWrl((const char*)buf.data(), buf.size(), mesh)) return E_FAIL;
    return RenderMeshDataToBitmap(mesh, width, height, outBitmap);
}

HRESULT RenderWrlStreamToWindow(IStream* stream, HWND hwnd) {
    if (!stream || !IsWindow(hwnd)) return E_INVALIDARG;
    std::vector<uint8_t> buf;
    if (!ShellThumbs::ReadSourceBytes(nullptr, stream, buf)) return E_FAIL;
    MeshData mesh;
    if (!ParseWrl((const char*)buf.data(), buf.size(), mesh)) return E_FAIL;
    return RenderMeshDataToWindow(mesh, hwnd);
}

HRESULT RenderWrlToWindow(const wchar_t* filePath, HWND hwnd) {
    if (!filePath || !IsWindow(hwnd)) return E_INVALIDARG;
    std::vector<uint8_t> buf;
    if (!ShellThumbs::ReadSourceBytes(filePath, nullptr, buf)) return E_FAIL;
    MeshData mesh;
    if (!ParseWrl((const char*)buf.data(), buf.size(), mesh)) return E_FAIL;
    return RenderMeshDataToWindow(mesh, hwnd);
}
