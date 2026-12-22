// SPDX-License-Identifier: MIT
#pragma once
#include <objidl.h>
#include <windows.h>

// STL, 3MF, GLB, glTF, FBX, OBJ and PLY, told apart by their contents. Either argument may be missing;
// the stream is used when there is one. The path is also where a .gltf's own data file is looked for.
HRESULT RenderModelThumbnail(LPCWSTR path, IStream* stream, UINT width, UINT height, HBITMAP* out);
// Fills hwnd with a pane that loads in the background, then turns, pans and zooms.
HRESULT RenderModelPreview(LPCWSTR path, IStream* stream, HWND hwnd);
