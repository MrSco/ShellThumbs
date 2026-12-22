#pragma once
#include <windows.h>
#include <objidl.h>
#include <directxmath.h>
#include <vector>

struct Vertex3D {
    DirectX::XMFLOAT3 pos;
    DirectX::XMFLOAT3 normal;
};

struct MeshData {
    std::vector<Vertex3D> vertices;
    std::vector<uint32_t> indices;
    DirectX::XMFLOAT3 bMin{1e9f, 1e9f, 1e9f};
    DirectX::XMFLOAT3 bMax{-1e9f, -1e9f, -1e9f};
};

void GenerateMeshNormals(MeshData& mesh);
HRESULT RenderMeshDataToBitmap(const MeshData& mesh, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderMeshDataToWindow(const MeshData& mesh, HWND hwnd);

HRESULT RenderDaeToBitmap(LPCWSTR filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderDaeStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderDaeToWindow(LPCWSTR filePath, HWND hwnd);
HRESULT RenderDaeStreamToWindow(IStream* stream, HWND hwnd);

HRESULT RenderUsdzToBitmap(LPCWSTR filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderUsdzStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderUsdzToWindow(LPCWSTR filePath, HWND hwnd);
HRESULT RenderUsdzStreamToWindow(IStream* stream, HWND hwnd);

HRESULT RenderUsdToBitmap(LPCWSTR filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderUsdStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderUsdToWindow(LPCWSTR filePath, HWND hwnd);
HRESULT RenderUsdStreamToWindow(IStream* stream, HWND hwnd);

HRESULT RenderThreeDsToBitmap(LPCWSTR filePath, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderThreeDsStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap);
HRESULT RenderThreeDsToWindow(LPCWSTR filePath, HWND hwnd);
HRESULT RenderThreeDsStreamToWindow(IStream* stream, HWND hwnd);
