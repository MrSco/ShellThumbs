// SPDX-License-Identifier: MIT
// FormatMeta.cpp: Maps each supported file extension to its human-readable display name,
// description, and Segoe Fluent Icons glyph for the ShellThumbs management UI.
#include "FormatMeta.hpp"
#include "Utf8.hpp"

#include <string_view>
#include <unordered_map>

namespace ShellThumbs::App {

FormatMeta GetFormatMeta(const std::wstring& ext, const std::wstring& defaultName) {
    struct Entry {
        const char* name;
        const char* desc; // nullptr => use Utf8FromWide(ext)
        char32_t glyph;
    };

    static const std::unordered_map<std::wstring_view, Entry> kTable = {
        {L".svg", {"Scalable Vector Graphics", ".svg", U'\uEB9F'}},
        {L".md", {"Markdown", ".md, .markdown, .mdown, .mkdn, .mkd, .mdwn, .mdtxt, .mdtext", U'\uE943'}},
        {L".pdf", {"Portable Document Format", ".pdf", U'\uEA90'}},
        {L".gcode", {"Geometric Code", "Only .gcode files with embedded thumbnails are supported", U'\uF158'}},
        {L".bgcode", {"Binary Geometric Code", ".bgcode", U'\uF158'}},
        {L".qoi", {"Quite Ok Image", ".qoi", U'\uEB9F'}},
        {L".obj", {"Wavefront 3D Mesh", ".obj", U'\uF158'}},
        {L".fbx", {"Autodesk FBX 3D", ".fbx", U'\uF158'}},
        {L".glb", {"glTF 2.0 3D Model", nullptr, U'\uF158'}},
        {L".gltf", {"glTF 2.0 3D Model", nullptr, U'\uF158'}},
        {L".3mf", {"3D Manufacturing Format", ".3mf", U'\uF158'}},
        {L".stl", {"3D Stereolithography", ".stl", U'\uF158'}},
        {L".dxf", {"AutoCAD Drawing Exchange", ".dxf", U'\uE8B9'}},
        {L".dwg", {"AutoCAD Drawing Database", ".dwg", U'\uE8B9'}},
        {L".stp", {"STEP 3D CAD", nullptr, U'\uE8B9'}},
        {L".step", {"STEP 3D CAD", nullptr, U'\uE8B9'}},
        {L".igs", {"IGES 3D CAD", nullptr, U'\uE8B9'}},
        {L".iges", {"IGES 3D CAD", nullptr, U'\uE8B9'}},
        {L".3dm", {"Rhino 3D Model", ".3dm", U'\uF158'}},
        {L".3ds", {"Autodesk 3DS Studio", ".3ds", U'\uF158'}},
        {L".skp", {"SketchUp 3D Model", ".skp", U'\uF158'}},
        {L".max", {"Autodesk 3ds Max Scene", ".max", U'\uF158'}},
        {L".ply", {"Stanford Triangle 3D", ".ply", U'\uF158'}},
        {L".dae", {"COLLADA 3D Asset", ".dae", U'\uF158'}},
        {L".usdz", {"Universal Scene Description", nullptr, U'\uF158'}},
        {L".usd", {"Universal Scene Description", nullptr, U'\uF158'}},
        {L".c4d", {"Cinema 4D Scene", ".c4d", U'\uF158'}},
        {L".blend", {"Blender 3D Scene", ".blend", U'\uF158'}},
        {L".wrl", {"VRML 3D World", ".wrl", U'\uF158'}},
        {L".psd", {"Adobe Photoshop", ".psd", U'\uEB9F'}},
        {L".ai", {"Adobe Illustrator", ".ai", U'\uEB9F'}},
        {L".eps", {"Encapsulated PostScript", ".eps", U'\uEB9F'}},
        {L".indd", {"Adobe InDesign Document", nullptr, U'\uE8A5'}},
        {L".idml", {"Adobe InDesign Document", nullptr, U'\uE8A5'}},
        {L".ttf", {"Typography Font Specimen", nullptr, U'\uE8D2'}},
        {L".otf", {"Typography Font Specimen", nullptr, U'\uE8D2'}},
        {L".gco", {"CNC Numerical Control", nullptr, U'\uF158'}},
        {L".nc", {"CNC Numerical Control", nullptr, U'\uF158'}},
        {L".tap", {"CNC Numerical Control", nullptr, U'\uF158'}},
        {L".cdr", {"CorelDRAW Drawing", ".cdr", U'\uEB9F'}},
        {L".gif", {"Animated GIF", ".gif", U'\uEB9F'}},
        {L".apng", {"Animated PNG", ".apng", U'\uEB9F'}},
        {L".png", {"Portable Network Graphics", ".png", U'\uEB9F'}},
        {L".hdr", {"Radiance HDR", ".hdr", U'\uEA69'}},
        {L".exr", {"OpenEXR Image", ".exr", U'\uEA69'}},
        {L".cur", {"Windows Cursor", ".cur", U'\uE8B0'}},
        {L".kra", {"Krita Painting Document", ".kra", U'\uEA69'}},
        {L".f3d", {"Autodesk Fusion 360", ".f3d", U'\uE81E'}},
        {L".fcstd", {"FreeCAD Document", ".fcstd", U'\uE81E'}},
        {L".epub", {"Electronic Publication (EPUB)", ".epub", U'\uE7C3'}},
        {L".cbz", {"Comic Book Archive (ZIP)", ".cbz", U'\uE7C3'}},
        {L".ipt", {"Autodesk Inventor Part", ".ipt", U'\uE81E'}},
        {L".iam", {"Autodesk Inventor Assembly", ".iam", U'\uE81E'}},
        {L".sldprt", {"SolidWorks Part", ".sldprt", U'\uE81E'}},
        {L".sldasm", {"SolidWorks Assembly", ".sldasm", U'\uE81E'}},
        {L".psb", {"Photoshop Large Document", ".psb", U'\uEB9F'}},
        {L".tga", {"Truevision Targa Graphic", ".tga", U'\uEA69'}},
        {L".dds", {"DirectDraw Surface Texture", ".dds", U'\uEA69'}},
        {L".procreate", {"Procreate Artwork", ".procreate", U'\uEB9F'}},
        {L".wbmp", {"Wireless Application Protocol Bitmap", ".wbmp", U'\uEA69'}},
        {L".pcx", {"Personal Computer Exchange", ".pcx", U'\uEA69'}},
        {L".heic", {"High Efficiency Image", nullptr, U'\uEA69'}},
        {L".heif", {"High Efficiency Image", nullptr, U'\uEA69'}},
        {L".xcf", {"GIMP Image Document", ".xcf", U'\uEB9F'}},
        {L".csv", {"Comma-Separated Values Table", ".csv", U'\uF0E3'}},
        {L".tsv", {"Tab-Separated Values Table", ".tsv", U'\uF0E3'}},
        {L".rfa", {"Revit Family Architecture", ".rfa", U'\uE81E'}},
        {L".ms3d", {"MilkShape 3D Model", ".ms3d", U'\uF158'}},
    };

    if (auto it = kTable.find(ext); it != kTable.end()) {
        const Entry& e = it->second;
        return FormatMeta{
            e.name,
            e.desc ? std::string(e.desc) : Utf8FromWide(ext),
            MakeFluentGlyph(e.glyph),
        };
    }

    return FormatMeta{
        Utf8FromWide(defaultName),
        Utf8FromWide(ext),
        MakeFluentGlyph(U'\uE8A5'),
    };
}

} // namespace ShellThumbs::App
