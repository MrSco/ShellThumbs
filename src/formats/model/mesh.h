// SPDX-License-Identifier: MIT
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace mp {

struct V3 {
    float x, y, z;
};

struct V2 {
    float x, y;
};

// A picture stored in the model file. The readers only copy its bytes; DecodeTextures fills in the rest.
struct Image {
    std::vector<uint8_t> file;            // PNG or JPEG, as in the model file
    uint32_t w = 0, h = 0, levels = 0;    // levels: the picture plus its half-size copies; 0 = not decoded
    std::vector<uint32_t> px;             // 0xAARRGGBB, each level after the last
};

enum class Wrap : uint32_t { Repeat, Clamp, Mirror };

// How a triangle's picture is applied.
struct Material {
    uint32_t image = 0;
    Wrap wrapU = Wrap::Repeat, wrapV = Wrap::Repeat;
    float cutoff = 0;   // pixels less opaque than this (0..1) are left out
    bool tinted = true; // multiply by the triangle's colour
};

// Triangle mesh in millimetres, world space, Z up (the 3D printing convention).
struct Mesh {
    std::vector<V3> verts;
    std::vector<uint32_t> idx;       // 3 per triangle
    std::vector<uint32_t> triColor;  // 0xAARRGGBB per triangle; empty = use default colour

    // All four are empty when the model has no pictures.
    std::vector<V2> uv;              // per vertex; 0,0 is the picture's top left corner, 1,1 its bottom right
    std::vector<uint32_t> triMat;    // per triangle: 1 + index into materials, 0 = plain colour
    std::vector<Material> materials;
    std::vector<Image> images;

    void dropTextures() {
        uv = {};
        triMat = {};
        materials = {};
        images = {};
    }
    size_t triCount() const { return idx.size() / 3; }
    bool empty() const { return idx.empty(); }
};

struct Bounds {
    V3 min{0, 0, 0}, max{0, 0, 0};
    bool valid = false;
};

Bounds ComputeBounds(const Mesh& m);

// Leaves out triangles with a corner that is not a usable position.
void DropBadTriangles(Mesh& m);

// What a file turned into: a mesh, and/or a picture the file carries (3MF slicer thumbnails).
struct LoadedModel {
    Mesh mesh;
    std::vector<uint8_t> embeddedPng;  // used only when there is no mesh to draw
    std::string format;                // "STL", "3MF", "STEP", "IGES", "GLB", "glTF", "FBX", "OBJ", "PLY"
    std::string note;                  // e.g. "plate 1 of 3"
    std::string error;                 // set when nothing could be read
};

enum class FileKind { Unknown, Stl, ThreeMf, Step, Iges, Gltf, Fbx, Obj, Ply };

FileKind SniffKind(const uint8_t* data, size_t size);

// Reads a file stored beside the model, given its plain name; false = there isn't one. Only .gltf
// uses it (data in a .bin, pictures in .png/.jpg). See PlainName for the names it can be given.
using SiblingReader = std::function<bool(const std::string& name, std::vector<uint8_t>& out)>;

// Is this the name of a .bin, .png or .jpg in the model's own folder, and nothing else? Undoes %20 and
// the like. No folders, drives, streams, or addresses: those could point at a server or a device.
bool PlainName(const char* uri, std::string& name);

// Parses an in-memory file. Never throws; on failure LoadedModel::error is set.
// STEP and IGES are recognised but not read here: formats/step does those.
LoadedModel LoadModel(const uint8_t* data, size_t size, const SiblingReader& sibling = {});

bool LoadStl(const uint8_t* data, size_t size, Mesh& out);
bool Load3mf(const uint8_t* data, size_t size, LoadedModel& out);
bool LoadGltf(const uint8_t* data, size_t size, LoadedModel& out, const SiblingReader& sibling = {});
bool LoadFbx(const uint8_t* data, size_t size, LoadedModel& out);
bool LoadObj(const uint8_t* data, size_t size, LoadedModel& out);
bool LoadPly(const uint8_t* data, size_t size, LoadedModel& out);

}  // namespace mp
