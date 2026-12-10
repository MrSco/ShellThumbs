// SPDX-License-Identifier: MIT
// FormatRegistry.cpp: Central registry of 171 primary formats and CLSID/extension lookup dispatchers.
#include "FormatRegistry.h"
#include "Guids.h"
#include "CodeExtensions.h"
#include <unordered_map>
#include <cwctype>

#ifndef SHELLTHUMBS_APP
#include "../formats/svg/SvgRender.h"
#include "../formats/sbsar/SbsarRender.h"
#include "../formats/psd/PsdRender.h"
#include "../formats/dxf/DxfRender.h"
#include "../formats/model3d/Model3DRender.h"
#include "../formats/vector/VectorRender.h"
#include "../formats/font/FontRender.h"
#include "../formats/gcode/GcodeRender.h"
#include "../formats/dwg/DwgRender.h"
#include "../formats/rhino3dm/Rhino3dmRender.h"
#include "../formats/step/StepRender.h"
#include "../formats/c4d/C4dRender.h"
#include "../formats/pdf/PdfRender.h"
#include "../formats/gif/GifRender.h"
#include "../formats/cdr/CdrRender.h"
#include "../formats/skp/SkpRender.h"
#include "../formats/max/MaxRender.h"
#include "../formats/code/CodeRender.h"
#include "../formats/markdown/MarkdownRender.h"
#include "../formats/qoi/QoiRender.h"
#include "../formats/indd/InddRender.h"
#include "../formats/blend/BlendRender.h"
#include "../formats/raw/CameraRawRender.h"
#include "../formats/texture/TextureRender.h"
#include "../formats/apng/ApngRender.h"
#include "../formats/hdr/HdrRender.h"
#include "../formats/cur/CurRender.h"
#include "../formats/kra/KraRender.h"
#include "../formats/f3d/F3dRender.h"
#include "../formats/fcstd/FcstdRender.h"
#include "../formats/epub/EpubRender.h"
#include "../formats/ipt/IptRender.h"
#include "../formats/wbmp/WbmpRender.h"
#include "../formats/pcx/PcxRender.h"
#include "../formats/heic/HeicRender.h"
#include "../formats/xcf/XcfRender.h"
#include "../formats/solidworks/SolidWorksRender.h"
#include "../formats/cbz/CbzRender.h"
#include "../formats/procreate/ProcreateRender.h"
#include "../formats/csv/CsvRender.h"
#include "../formats/amf/AmfRender.h"
#include "../formats/dwf/DwfRender.h"
#include "../formats/flt/FltRender.h"
#include "../formats/rfa/RfaRender.h"
#include "../formats/ms3d/Ms3dRender.h"
#include "../formats/wrl/WrlRender.h"
#include "../formats/zipdoc/ZipDocRender.h"
#include "../formats/artmisc/ArtMiscRender.h"
#include <shlwapi.h>
#include <wrl/client.h>
#pragma comment(lib, "shlwapi.lib")
#endif

namespace ShellThumbs {

#ifdef SHELLTHUMBS_APP
#define ST_HANDLERS(thumbFn, prevFn) nullptr, nullptr
#else
#define ST_HANDLERS(thumbFn, prevFn) thumbFn, prevFn

namespace {

// =========================================================================
// Shared Dispatch Helpers for Format Handlers
// =========================================================================

#define DEFINE_FORMAT_HANDLERS_PATH_FIRST(Prefix, Type)                                                                \
    static HRESULT Prefix##Thumb(LPCWSTR path, IStream* stream, UINT width, UINT height, HBITMAP* outBmp) {            \
        if (path && *path) return Render##Type##ToBitmap(path, width, height, outBmp);                                 \
        if (stream) return Render##Type##StreamToBitmap(stream, width, height, outBmp);                                \
        return E_FAIL;                                                                                                 \
    }                                                                                                                  \
    static HRESULT Prefix##Prev(LPCWSTR path, IStream* stream, HWND hwnd) {                                            \
        if (path && *path) return Render##Type##ToWindow(path, hwnd);                                                  \
        if (stream) return Render##Type##StreamToWindow(stream, hwnd);                                                 \
        return E_FAIL;                                                                                                 \
    }

#define DEFINE_FORMAT_HANDLERS_STREAM_FIRST(Prefix, Type)                                                              \
    static HRESULT Prefix##Thumb(LPCWSTR path, IStream* stream, UINT width, UINT height, HBITMAP* outBmp) {            \
        if (stream) return Render##Type##StreamToBitmap(stream, width, height, outBmp);                                \
        if (path && *path) return Render##Type##ToBitmap(path, width, height, outBmp);                                 \
        return E_FAIL;                                                                                                 \
    }                                                                                                                  \
    static HRESULT Prefix##Prev(LPCWSTR path, IStream* stream, HWND hwnd) {                                            \
        if (stream) return Render##Type##StreamToWindow(stream, hwnd);                                                 \
        if (path && *path) return Render##Type##ToWindow(path, hwnd);                                                  \
        return E_FAIL;                                                                                                 \
    }

// Custom Handlers
// SVG (stream parser; if given path, creates stream via SHCreateStreamOnFileEx)
HRESULT SvgThumb(LPCWSTR path, IStream* stream, UINT width, UINT height, HBITMAP* outBmp) {
    if (stream) return RenderSvgToBitmap(stream, width, height, outBmp);
    if (path) {
        Microsoft::WRL::ComPtr<IStream> s;
        if (SUCCEEDED(SHCreateStreamOnFileEx(path, STGM_READ | STGM_SHARE_DENY_NONE, 0, FALSE, nullptr, &s))) {
            return RenderSvgToBitmap(s.Get(), width, height, outBmp);
        }
    }
    return E_FAIL;
}
HRESULT SvgPrev(LPCWSTR path, IStream* stream, HWND hwnd) {
    if (stream) return RenderSvgToWindow(stream, hwnd);
    if (path) {
        Microsoft::WRL::ComPtr<IStream> s;
        if (SUCCEEDED(SHCreateStreamOnFileEx(path, STGM_READ | STGM_SHARE_DENY_NONE, 0, FALSE, nullptr, &s))) {
            return RenderSvgToWindow(s.Get(), hwnd);
        }
    }
    return E_FAIL;
}

// GLTF (tries path, falls back to stream with stream rewind)
HRESULT GltfThumb(LPCWSTR path, IStream* stream, UINT width, UINT height, HBITMAP* outBmp) {
    if (path && *path) {
        HRESULT hr = RenderGltfToBitmap(path, width, height, outBmp);
        if (SUCCEEDED(hr) && *outBmp) return hr;
    }
    if (stream) {
        LARGE_INTEGER zero{};
        stream->Seek(zero, STREAM_SEEK_SET, nullptr);
        return RenderGltfStreamToBitmap(stream, width, height, outBmp);
    }
    return E_FAIL;
}
HRESULT GltfPrev(LPCWSTR path, IStream* stream, HWND hwnd) {
    if (path && *path) return RenderGltfToWindow(path, hwnd);
    if (stream) return RenderGltfStreamToWindow(stream, hwnd);
    return E_FAIL;
}

// PDF (unified signature)
HRESULT PdfThumb(LPCWSTR path, IStream* stream, UINT width, UINT height, HBITMAP* outBmp) {
    return RenderPdfToBitmap(path, stream, width, height, outBmp);
}
HRESULT PdfPrev(LPCWSTR path, IStream* stream, HWND hwnd) {
    return RenderPdfToWindow(path, stream, hwnd);
}

// GIF
HRESULT GifPrev(LPCWSTR path, IStream* stream, HWND hwnd) {
    return RenderGifToWindow(path, stream, hwnd);
}

// APNG
HRESULT ApngThumb(LPCWSTR path, IStream* stream, UINT width, UINT height, HBITMAP* outBmp) {
    if (path && *path) return RenderApngToBitmap(path, width, height, outBmp);
    if (stream) return RenderApngStreamToBitmap(stream, width, height, outBmp);
    return E_FAIL;
}
HRESULT ApngPrev(LPCWSTR path, IStream* stream, HWND hwnd) {
    return RenderApngToWindow(path, stream, hwnd);
}

// Blender
HRESULT BlendThumb(LPCWSTR path, IStream* stream, UINT width, UINT height, HBITMAP* outBmp) {
    if (stream) return RenderBlendToBitmap(stream, width, height, outBmp);
    if (path) {
        Microsoft::WRL::ComPtr<IStream> s;
        if (SUCCEEDED(SHCreateStreamOnFileEx(path, STGM_READ | STGM_SHARE_DENY_NONE, 0, FALSE, nullptr, &s))) {
            return RenderBlendToBitmap(s.Get(), width, height, outBmp);
        }
    }
    return E_FAIL;
}
HRESULT BlendPrev(LPCWSTR path, IStream* stream, HWND hwnd) {
    RECT rc = {};
    GetClientRect(hwnd, &rc);
    if (stream) return RenderBlendToWindow(stream, hwnd, rc);
    if (path) {
        Microsoft::WRL::ComPtr<IStream> s;
        if (SUCCEEDED(SHCreateStreamOnFileEx(path, STGM_READ | STGM_SHARE_DENY_NONE, 0, FALSE, nullptr, &s))) {
            return RenderBlendToWindow(s.Get(), hwnd, rc);
        }
    }
    return E_FAIL;
}

// Markdown (preview only)
HRESULT MarkdownPrev(LPCWSTR path, IStream* stream, HWND hwnd) {
    if (path && *path) return RenderMarkdownToWindow(path, hwnd);
    if (stream) return RenderMarkdownStreamToWindow(stream, hwnd);
    return E_FAIL;
}

// Standard Dispatch Handlers: Path-First Formats
DEFINE_FORMAT_HANDLERS_PATH_FIRST(Sbsar, Sbsar)
DEFINE_FORMAT_HANDLERS_PATH_FIRST(Obj, Obj)
DEFINE_FORMAT_HANDLERS_PATH_FIRST(Fbx, Fbx)
DEFINE_FORMAT_HANDLERS_PATH_FIRST(Glb, Glb)
DEFINE_FORMAT_HANDLERS_PATH_FIRST(Ttf, Ttf)
DEFINE_FORMAT_HANDLERS_PATH_FIRST(Otf, Otf)
DEFINE_FORMAT_HANDLERS_PATH_FIRST(Stl, Stl)
DEFINE_FORMAT_HANDLERS_PATH_FIRST(Gcode, Gcode)
DEFINE_FORMAT_HANDLERS_PATH_FIRST(Bgcode, Bgcode)
DEFINE_FORMAT_HANDLERS_PATH_FIRST(Cdr, Cdr)
DEFINE_FORMAT_HANDLERS_PATH_FIRST(Dwg, Dwg)
DEFINE_FORMAT_HANDLERS_PATH_FIRST(Rhino3dm, 3dm)
DEFINE_FORMAT_HANDLERS_PATH_FIRST(Step, Step)
DEFINE_FORMAT_HANDLERS_PATH_FIRST(Ply, Ply)
DEFINE_FORMAT_HANDLERS_PATH_FIRST(Dae, Dae)
DEFINE_FORMAT_HANDLERS_PATH_FIRST(Usdz, Usdz)
DEFINE_FORMAT_HANDLERS_PATH_FIRST(C4d, C4d)
DEFINE_FORMAT_HANDLERS_PATH_FIRST(Usd, Usd)
DEFINE_FORMAT_HANDLERS_PATH_FIRST(Iges, Iges)
DEFINE_FORMAT_HANDLERS_PATH_FIRST(Code, Code)
DEFINE_FORMAT_HANDLERS_PATH_FIRST(Qoi, Qoi)
DEFINE_FORMAT_HANDLERS_PATH_FIRST(Indd, Indd)
DEFINE_FORMAT_HANDLERS_PATH_FIRST(Idml, Idml)

// Standard Dispatch Handlers: Stream-First Formats
DEFINE_FORMAT_HANDLERS_STREAM_FIRST(Psd, Psd)
DEFINE_FORMAT_HANDLERS_STREAM_FIRST(Dxf, Dxf)
DEFINE_FORMAT_HANDLERS_STREAM_FIRST(Eps, Eps)
DEFINE_FORMAT_HANDLERS_STREAM_FIRST(Ai, Ai)
DEFINE_FORMAT_HANDLERS_STREAM_FIRST(ThreeDs, ThreeDs)
DEFINE_FORMAT_HANDLERS_STREAM_FIRST(Skp, Skp)
DEFINE_FORMAT_HANDLERS_STREAM_FIRST(Max, Max)
DEFINE_FORMAT_HANDLERS_STREAM_FIRST(CameraRaw, CameraRaw)
DEFINE_FORMAT_HANDLERS_STREAM_FIRST(Texture, Texture)
DEFINE_FORMAT_HANDLERS_STREAM_FIRST(Hdr, Hdr)
DEFINE_FORMAT_HANDLERS_STREAM_FIRST(Exr, Exr)
DEFINE_FORMAT_HANDLERS_STREAM_FIRST(Cur, Cur)
DEFINE_FORMAT_HANDLERS_STREAM_FIRST(Kra, Kra)
DEFINE_FORMAT_HANDLERS_STREAM_FIRST(F3d, F3d)
DEFINE_FORMAT_HANDLERS_STREAM_FIRST(Fcstd, Fcstd)
DEFINE_FORMAT_HANDLERS_STREAM_FIRST(Epub, Epub)
DEFINE_FORMAT_HANDLERS_STREAM_FIRST(Ipt, Ipt)
DEFINE_FORMAT_HANDLERS_STREAM_FIRST(Wbmp, Wbmp)
DEFINE_FORMAT_HANDLERS_STREAM_FIRST(Pcx, Pcx)
DEFINE_FORMAT_HANDLERS_STREAM_FIRST(Heic, Heic)
DEFINE_FORMAT_HANDLERS_STREAM_FIRST(Xcf, Xcf)
DEFINE_FORMAT_HANDLERS_STREAM_FIRST(Sldprt, SolidWorks)
DEFINE_FORMAT_HANDLERS_STREAM_FIRST(Cbz, Cbz)
DEFINE_FORMAT_HANDLERS_STREAM_FIRST(Procreate, Procreate)
DEFINE_FORMAT_HANDLERS_STREAM_FIRST(Amf, Amf)
DEFINE_FORMAT_HANDLERS_STREAM_FIRST(Dwf, Dwf)
DEFINE_FORMAT_HANDLERS_STREAM_FIRST(Flt, Flt)
DEFINE_FORMAT_HANDLERS_STREAM_FIRST(Rfa, Rfa)
DEFINE_FORMAT_HANDLERS_STREAM_FIRST(Ms3d, Ms3d)
DEFINE_FORMAT_HANDLERS_STREAM_FIRST(Csv, Csv)
DEFINE_FORMAT_HANDLERS_STREAM_FIRST(Tsv, Tsv)
DEFINE_FORMAT_HANDLERS_STREAM_FIRST(ZipDoc, ZipDoc)
DEFINE_FORMAT_HANDLERS_STREAM_FIRST(LightBurn, LightBurn)
DEFINE_FORMAT_HANDLERS_STREAM_FIRST(Pdn, Pdn)
DEFINE_FORMAT_HANDLERS_STREAM_FIRST(Affinity, Affinity)
DEFINE_FORMAT_HANDLERS_STREAM_FIRST(Clip, Clip)
DEFINE_FORMAT_HANDLERS_STREAM_FIRST(Resin, Resin)
DEFINE_FORMAT_HANDLERS_STREAM_FIRST(Vectric, Vectric)

HRESULT WrlThumb(LPCWSTR p, IStream* s, UINT w, UINT h, HBITMAP* out) {
    if (s) return RenderWrlStreamToBitmap(s, w, h, out);
    return p ? RenderWrlToBitmap(p, w, h, out) : E_INVALIDARG;
}
HRESULT WrlPrev(LPCWSTR p, IStream* s, HWND hwnd) {
    if (s) return RenderWrlStreamToWindow(s, hwnd);
    return p ? RenderWrlToWindow(p, hwnd) : E_INVALIDARG;
}

} // namespace

#endif

const std::vector<FormatDescriptor>& FormatRegistry::GetAllFormats() {
    static const std::vector<FormatDescriptor> s_formats = {
        {L".svg", L"Vector Graphic", L".SVG", L"ShellThumbs SVG Preview Handler", CLSID_FastSvgThumbnailProvider,
         CLSID_FastSvgPreviewHandler, ST_HANDLERS(SvgThumb, SvgPrev), false, FormatCategory::Svg},
        {L".psd", L"Photoshop PSD", L".PSD", L"Photoshop PSD Preview Handler", CLSID_PsdThumbnailProvider,
         CLSID_PsdPreviewHandler, ST_HANDLERS(PsdThumb, PsdPrev), false, FormatCategory::Vector},
        {L".dxf", L"AutoCAD Drawing", L".DXF", L"AutoCAD DXF Preview Handler", CLSID_DxfThumbnailProvider,
         CLSID_DxfPreviewHandler, ST_HANDLERS(DxfThumb, DxfPrev), false, FormatCategory::Cad},
        {L".obj", L"Wavefront 3D", L".OBJ", L"Wavefront OBJ 3D Preview Handler", CLSID_ObjThumbnailProvider,
         CLSID_ObjPreviewHandler, ST_HANDLERS(ObjThumb, ObjPrev), false, FormatCategory::Mesh3D},
        {L".fbx", L"Autodesk 3D", L".FBX", L"Autodesk FBX 3D Preview Handler", CLSID_FbxThumbnailProvider,
         CLSID_FbxPreviewHandler, ST_HANDLERS(FbxThumb, FbxPrev), false, FormatCategory::Mesh3D},
        {L".glb", L"glTF 2.0 Binary 3D", L".GLB", L"glTF Binary 3D Preview Handler", CLSID_GlbThumbnailProvider,
         CLSID_GlbPreviewHandler, ST_HANDLERS(GlbThumb, GlbPrev), false, FormatCategory::Mesh3D},
        {L".eps", L"Encapsulated PostScript", L".EPS", L"Encapsulated PostScript Preview Handler",
         CLSID_EpsThumbnailProvider, CLSID_EpsPreviewHandler, ST_HANDLERS(EpsThumb, EpsPrev), false,
         FormatCategory::Vector},
        {L".ai", L"Adobe Illustrator Artwork", L".AI", L"Adobe Illustrator Preview Handler", CLSID_AiThumbnailProvider,
         CLSID_AiPreviewHandler, ST_HANDLERS(AiThumb, AiPrev), false, FormatCategory::Vector},
        {L".ttf", L"TrueType Font", L".TTF", L"TrueType Font Preview Handler", CLSID_TtfThumbnailProvider,
         CLSID_TtfPreviewHandler, ST_HANDLERS(TtfThumb, TtfPrev), false, FormatCategory::Font},
        {L".otf", L"OpenType Font", L".OTF", L"OpenType Font Preview Handler", CLSID_OtfThumbnailProvider,
         CLSID_OtfPreviewHandler, ST_HANDLERS(OtfThumb, OtfPrev), false, FormatCategory::Font},
        {L".stl", L"3D Stereolithography", L".STL", L"3D STL Preview Handler", CLSID_StlThumbnailProvider,
         CLSID_StlPreviewHandler, ST_HANDLERS(StlThumb, StlPrev), false, FormatCategory::Mesh3D},
        {L".gcode", L"G-code Toolpath", L".GCODE", L"G-code Preview Handler", CLSID_GcodeThumbnailProvider,
         CLSID_GcodePreviewHandler, ST_HANDLERS(GcodeThumb, GcodePrev), false, FormatCategory::Cnc},
        {L".dwg", L"AutoCAD Drawing", L".DWG", L"AutoCAD DWG Preview Handler", CLSID_DwgThumbnailProvider,
         CLSID_DwgPreviewHandler, ST_HANDLERS(DwgThumb, DwgPrev), false, FormatCategory::Cad},
        {L".3dm", L"Rhino 3D Model", L".3DM", L"Rhino 3DM Preview Handler", CLSID_3dmThumbnailProvider,
         CLSID_3dmPreviewHandler, ST_HANDLERS(Rhino3dmThumb, Rhino3dmPrev), false, FormatCategory::Mesh3D},
        {L".stp", L"STEP 3D CAD", L".STP", L"STEP 3D CAD Preview Handler", CLSID_StpThumbnailProvider,
         CLSID_StpPreviewHandler, ST_HANDLERS(StepThumb, StepPrev), false, FormatCategory::Cad},
        {L".step", L"STEP 3D CAD", L".STEP", L"STEP 3D CAD Preview Handler", CLSID_StpThumbnailProvider,
         CLSID_StpPreviewHandler, ST_HANDLERS(StepThumb, StepPrev), false, FormatCategory::Cad},
        {L".ply", L"Stanford Triangle 3D", L".PLY", L"Stanford PLY 3D Preview Handler", CLSID_PlyThumbnailProvider,
         CLSID_PlyPreviewHandler, ST_HANDLERS(PlyThumb, PlyPrev), false, FormatCategory::Mesh3D},
        {L".dae", L"COLLADA 3D Asset", L".DAE", L"COLLADA 3D Preview Handler", CLSID_DaeThumbnailProvider,
         CLSID_DaePreviewHandler, ST_HANDLERS(DaeThumb, DaePrev), false, FormatCategory::Mesh3D},
        {L".usdz", L"Universal Scene Description", L".USDZ", L"USDZ 3D Preview Handler", CLSID_UsdzThumbnailProvider,
         CLSID_UsdzPreviewHandler, ST_HANDLERS(UsdzThumb, UsdzPrev), false, FormatCategory::Mesh3D},
        {L".gltf", L"glTF 2.0 3D Model", L".GLTF", L"glTF 3D Preview Handler", CLSID_GltfThumbnailProvider,
         CLSID_GltfPreviewHandler, ST_HANDLERS(GltfThumb, GltfPrev), true /* preferFilePath for companion bin */,
         FormatCategory::Mesh3D},
        {L".c4d", L"Cinema 4D Project", L".C4D", L"Cinema 4D Preview Handler", CLSID_C4dThumbnailProvider,
         CLSID_C4dPreviewHandler, ST_HANDLERS(C4dThumb, C4dPrev), false, FormatCategory::Mesh3D},
        {L".pdf", L"PDF Document", L".PDF", L"PDF Document Preview Handler", CLSID_PdfThumbnailProvider,
         CLSID_PdfPreviewHandler, ST_HANDLERS(PdfThumb, PdfPrev), false, FormatCategory::Document},
        {L".gif", L"GIF Animation", L".GIF", L"ShellThumbs GIF Preview Handler", CLSID_NULL, CLSID_GifPreviewHandler,
         ST_HANDLERS(nullptr, GifPrev), false, FormatCategory::Media},
        {L".usd", L"Universal Scene Description", L".USD", L"USD 3D Preview Handler", CLSID_UsdThumbnailProvider,
         CLSID_UsdPreviewHandler, ST_HANDLERS(UsdThumb, UsdPrev), false, FormatCategory::Mesh3D},
        {L".igs", L"Initial Graphics Exchange (IGES)", L".IGS", L"IGES CAD Preview Handler",
         CLSID_IgesThumbnailProvider, CLSID_IgesPreviewHandler, ST_HANDLERS(IgesThumb, IgesPrev), false,
         FormatCategory::Cad},
        {L".iges", L"Initial Graphics Exchange (IGES)", L".IGES", L"IGES CAD Preview Handler",
         CLSID_IgesThumbnailProvider, CLSID_IgesPreviewHandler, ST_HANDLERS(IgesThumb, IgesPrev), false,
         FormatCategory::Cad},
        {L".nc", L"CNC Numerical Control Toolpath", L".NC", L"CNC Toolpath Preview Handler", CLSID_NcThumbnailProvider,
         CLSID_NcPreviewHandler, ST_HANDLERS(GcodeThumb, GcodePrev), false, FormatCategory::Cnc},
        {L".tap", L"Mach3 / CNC Toolpath", L".TAP", L"CNC Toolpath Preview Handler", CLSID_TapThumbnailProvider,
         CLSID_TapPreviewHandler, ST_HANDLERS(GcodeThumb, GcodePrev), false, FormatCategory::Cnc},
        {L".gco", L"G-code Toolpath", L".GCO", L"G-code Preview Handler", CLSID_GcoThumbnailProvider,
         CLSID_GcoPreviewHandler, ST_HANDLERS(GcodeThumb, GcodePrev), false, FormatCategory::Cnc},
        {L".bgcode", L"Prusa Binary G-code", L".BGCODE", L"Binary G-code Preview Handler",
         CLSID_BgcodeThumbnailProvider, CLSID_BgcodePreviewHandler, ST_HANDLERS(BgcodeThumb, BgcodePrev), false,
         FormatCategory::Cnc},
        {L".cdr", L"CorelDRAW Drawing", L".CDR", L"CorelDRAW Drawing Preview Handler", CLSID_CdrThumbnailProvider,
         CLSID_CdrPreviewHandler, ST_HANDLERS(CdrThumb, CdrPrev), false, FormatCategory::Vector},
        {L".ngc", L"CNC Numerical Control Toolpath", L".NGC", L"CNC Toolpath Preview Handler",
         CLSID_NgcThumbnailProvider, CLSID_NgcPreviewHandler, ST_HANDLERS(GcodeThumb, GcodePrev), false,
         FormatCategory::Cnc},
        {L".3ds", L"Autodesk 3D Studio", L".3DS", L"Autodesk 3DS Preview Handler", CLSID_ThreeDsThumbnailProvider,
         CLSID_ThreeDsPreviewHandler, ST_HANDLERS(ThreeDsThumb, ThreeDsPrev), false, FormatCategory::Mesh3D},
        {L".skp", L"SketchUp 3D Model", L".SKP", L"SketchUp 3D Model Preview Handler", CLSID_SkpThumbnailProvider,
         CLSID_SkpPreviewHandler, ST_HANDLERS(SkpThumb, SkpPrev), false, FormatCategory::Mesh3D},
        {L".max", L"Autodesk 3ds Max Scene", L".MAX", L"3ds Max Scene Preview Handler", CLSID_MaxThumbnailProvider,
         CLSID_MaxPreviewHandler, ST_HANDLERS(MaxThumb, MaxPrev), false, FormatCategory::Mesh3D},
        {L".qoi", L"Quite OK Image", L".QOI", L"QOI Image Preview Handler", CLSID_QoiThumbnailProvider,
         CLSID_QoiPreviewHandler, ST_HANDLERS(QoiThumb, QoiPrev), false, FormatCategory::Media},
        {L".indd", L"Adobe InDesign Document", L".INDD", L"InDesign Document Preview Handler",
         CLSID_InddThumbnailProvider, CLSID_InddPreviewHandler, ST_HANDLERS(InddThumb, InddPrev), false,
         FormatCategory::Vector},
        {L".idml", L"InDesign Markup Language", L".IDML", L"InDesign Markup Language Preview Handler",
         CLSID_IdmlThumbnailProvider, CLSID_IdmlPreviewHandler, ST_HANDLERS(IdmlThumb, IdmlPrev), false,
         FormatCategory::Vector},
        {L".blend", L"Blender 3D Project", L".BLEND", L"Blender 3D Preview Handler", CLSID_BlendThumbnailProvider,
         CLSID_BlendPreviewHandler, ST_HANDLERS(BlendThumb, BlendPrev), false, FormatCategory::Mesh3D},
        // Camera RAW Formats
        {L".cr2", L"Canon Raw Image", L".CR2", L"Canon Raw Preview Handler", CLSID_NULL, CLSID_Cr2PreviewHandler,
         ST_HANDLERS(CameraRawThumb, CameraRawPrev), false, FormatCategory::Raw},
        {L".cr3", L"Canon Raw Image v3", L".CR3", L"Canon Raw v3 Preview Handler", CLSID_NULL, CLSID_Cr3PreviewHandler,
         ST_HANDLERS(CameraRawThumb, CameraRawPrev), false, FormatCategory::Raw},
        {L".nef", L"Nikon Electronic Format", L".NEF", L"Nikon NEF Preview Handler", CLSID_NULL,
         CLSID_NefPreviewHandler, ST_HANDLERS(CameraRawThumb, CameraRawPrev), false, FormatCategory::Raw},
        {L".arw", L"Sony Alpha Raw", L".ARW", L"Sony Alpha Raw Preview Handler", CLSID_NULL, CLSID_ArwPreviewHandler,
         ST_HANDLERS(CameraRawThumb, CameraRawPrev), false, FormatCategory::Raw},
        {L".dng", L"Adobe Digital Negative", L".DNG", L"Adobe DNG Preview Handler", CLSID_NULL, CLSID_DngPreviewHandler,
         ST_HANDLERS(CameraRawThumb, CameraRawPrev), false, FormatCategory::Raw},
        {L".orf", L"Olympus Raw Format", L".ORF", L"Olympus Raw Preview Handler", CLSID_OrfThumbnailProvider,
         CLSID_OrfPreviewHandler, ST_HANDLERS(CameraRawThumb, CameraRawPrev), false, FormatCategory::Raw},
        {L".rw2", L"Panasonic Lumix Raw", L".RW2", L"Panasonic Lumix Raw Preview Handler", CLSID_NULL,
         CLSID_Rw2PreviewHandler, ST_HANDLERS(CameraRawThumb, CameraRawPrev), false, FormatCategory::Raw},
        {L".pef", L"Pentax Electronic Format", L".PEF", L"Pentax Raw Preview Handler", CLSID_NULL,
         CLSID_PefPreviewHandler, ST_HANDLERS(CameraRawThumb, CameraRawPrev), false, FormatCategory::Raw},
        {L".raf", L"Fujifilm Raw Format", L".RAF", L"Fujifilm Raw Preview Handler", CLSID_RafThumbnailProvider,
         CLSID_RafPreviewHandler, ST_HANDLERS(CameraRawThumb, CameraRawPrev), false, FormatCategory::Raw},
        // Large DTP & Game Textures
        {L".psb", L"Photoshop Large Document", L".PSB", L"Photoshop Large Document Preview Handler",
         CLSID_PsbThumbnailProvider, CLSID_PsbPreviewHandler, ST_HANDLERS(PsdThumb, PsdPrev), false,
         FormatCategory::Vector},
        {L".tga", L"Truevision Targa Graphic", L".TGA", L"TGA Image Preview Handler", CLSID_TgaThumbnailProvider,
         CLSID_TgaPreviewHandler, ST_HANDLERS(TextureThumb, TexturePrev), false, FormatCategory::Media},
        {L".dds", L"DirectDraw Surface Texture", L".DDS", L"DDS Texture Preview Handler", CLSID_DdsThumbnailProvider,
         CLSID_DdsPreviewHandler, ST_HANDLERS(TextureThumb, TexturePrev), false, FormatCategory::Media},
        {L".apng", L"Animated Portable Network Graphics", L".APNG", L"ShellThumbs APNG Preview Handler",
         CLSID_ApngThumbnailProvider, CLSID_ApngPreviewHandler, ST_HANDLERS(ApngThumb, ApngPrev), false,
         FormatCategory::Media},
        {L".png", L"Portable Network Graphics", L".PNG", L"ShellThumbs PNG Preview Handler", CLSID_NULL,
         CLSID_ApngPreviewHandler, ST_HANDLERS(nullptr, ApngPrev), false, FormatCategory::Media},
        // High Dynamic Range (HDR) Formats
        {L".hdr", L"Radiance High Dynamic Range Image", L".HDR", L"ShellThumbs HDR Preview Handler",
         CLSID_HdrThumbnailProvider, CLSID_HdrPreviewHandler, ST_HANDLERS(HdrThumb, HdrPrev), false,
         FormatCategory::Media},
        {L".exr", L"OpenEXR Image", L".EXR", L"ShellThumbs EXR Preview Handler", CLSID_ExrThumbnailProvider,
         CLSID_ExrPreviewHandler, ST_HANDLERS(ExrThumb, ExrPrev), false, FormatCategory::Media},
        {L".cur", L"Windows Cursor", L".CUR", L"ShellThumbs Cursor Preview Handler", CLSID_CurThumbnailProvider,
         CLSID_CurPreviewHandler, ST_HANDLERS(CurThumb, CurPrev), false, FormatCategory::Media},
        // Embedded Thumbnail & Container Formats
        {L".kra", L"Krita Painting Document", L".KRA", L"Krita Painting Document Preview Handler",
         CLSID_KraThumbnailProvider, CLSID_KraPreviewHandler, ST_HANDLERS(KraThumb, KraPrev), false,
         FormatCategory::Media},
        {L".f3d", L"Autodesk Fusion 360 Archive", L".F3D", L"Fusion 360 3D Preview Handler", CLSID_F3dThumbnailProvider,
         CLSID_F3dPreviewHandler, ST_HANDLERS(F3dThumb, F3dPrev), false, FormatCategory::Cad},
        {L".fcstd", L"FreeCAD Document", L".FCSTD", L"FreeCAD Document Preview Handler", CLSID_FcstdThumbnailProvider,
         CLSID_FcstdPreviewHandler, ST_HANDLERS(FcstdThumb, FcstdPrev), false, FormatCategory::Cad},
        {L".epub", L"Electronic Publication (EPUB)", L".EPUB", L"EPUB Document Preview Handler",
         CLSID_EpubThumbnailProvider, CLSID_EpubPreviewHandler, ST_HANDLERS(EpubThumb, EpubPrev), false,
         FormatCategory::Document},
        {L".ipt", L"Autodesk Inventor Part", L".IPT", L"Inventor Part Preview Handler", CLSID_IptThumbnailProvider,
         CLSID_IptPreviewHandler, ST_HANDLERS(IptThumb, IptPrev), false, FormatCategory::Cad},
        {L".wbmp", L"Wireless Application Protocol Bitmap", L".WBMP", L"WBMP Image Preview Handler",
         CLSID_WbmpThumbnailProvider, CLSID_WbmpPreviewHandler, ST_HANDLERS(WbmpThumb, WbmpPrev), false,
         FormatCategory::Media},
        {L".pcx", L"Personal Computer Exchange", L".PCX", L"PCX Image Preview Handler", CLSID_PcxThumbnailProvider,
         CLSID_PcxPreviewHandler, ST_HANDLERS(PcxThumb, PcxPrev), false, FormatCategory::Media},
        {L".heic", L"High Efficiency Image Container", L".HEIC", L"HEIC Image Preview Handler",
         CLSID_HeicThumbnailProvider, CLSID_HeicPreviewHandler, ST_HANDLERS(HeicThumb, HeicPrev), false,
         FormatCategory::Media},
        {L".heif", L"High Efficiency Image Format", L".HEIF", L"HEIF Image Preview Handler",
         CLSID_HeicThumbnailProvider, CLSID_HeicPreviewHandler, ST_HANDLERS(HeicThumb, HeicPrev), false,
         FormatCategory::Media},
        {L".xcf", L"GIMP Image Document", L".XCF", L"GIMP XCF Preview Handler", CLSID_XcfThumbnailProvider,
         CLSID_XcfPreviewHandler, ST_HANDLERS(XcfThumb, XcfPrev), false, FormatCategory::Media},
        {L".sldprt", L"SolidWorks Part", L".SLDPRT", L"SolidWorks Part Preview Handler", CLSID_SldprtThumbnailProvider,
         CLSID_SldprtPreviewHandler, ST_HANDLERS(SldprtThumb, SldprtPrev), false, FormatCategory::Cad},
        {L".sldasm", L"SolidWorks Assembly", L".SLDASM", L"SolidWorks Assembly Preview Handler",
         CLSID_SldasmThumbnailProvider, CLSID_SldasmPreviewHandler, ST_HANDLERS(SldprtThumb, SldprtPrev), false,
         FormatCategory::Cad},
        {L".iam", L"Autodesk Inventor Assembly", L".IAM", L"Inventor Assembly Preview Handler",
         CLSID_IamThumbnailProvider, CLSID_IamPreviewHandler, ST_HANDLERS(IptThumb, IptPrev), false,
         FormatCategory::Cad},
        {L".cbz", L"Comic Book Archive (ZIP)", L".CBZ", L"Comic Book Archive Preview Handler",
         CLSID_CbzThumbnailProvider, CLSID_CbzPreviewHandler, ST_HANDLERS(CbzThumb, CbzPrev), false,
         FormatCategory::Document},
        {L".procreate", L"Procreate Artwork", L".PROCREATE", L"Procreate Artwork Preview Handler",
         CLSID_ProcreateThumbnailProvider, CLSID_ProcreatePreviewHandler, ST_HANDLERS(ProcreateThumb, ProcreatePrev),
         false, FormatCategory::Media},
        {L".amf", L"Additive Manufacturing File", L".AMF", L"AMF 3D Preview Handler", CLSID_AmfThumbnailProvider,
         CLSID_AmfPreviewHandler, ST_HANDLERS(AmfThumb, AmfPrev), false, FormatCategory::Mesh3D},
        {L".dwf", L"Design Web Format", L".DWF", L"DWF Preview Handler", CLSID_DwfThumbnailProvider,
         CLSID_DwfPreviewHandler, ST_HANDLERS(DwfThumb, DwfPrev), false, FormatCategory::Cad},
        {L".flt", L"OpenFlight 3D Scene", L".FLT", L"OpenFlight Preview Handler", CLSID_FltThumbnailProvider,
         CLSID_FltPreviewHandler, ST_HANDLERS(FltThumb, FltPrev), false, FormatCategory::Mesh3D},
        {L".rfa", L"Revit Family Architecture", L".RFA", L"Revit Family Preview Handler", CLSID_RfaThumbnailProvider,
         CLSID_RfaPreviewHandler, ST_HANDLERS(RfaThumb, RfaPrev), false, FormatCategory::Cad},
        {L".ms3d", L"MilkShape 3D Model", L".MS3D", L"MilkShape 3D Preview Handler", CLSID_Ms3dThumbnailProvider,
         CLSID_Ms3dPreviewHandler, ST_HANDLERS(Ms3dThumb, Ms3dPrev), false, FormatCategory::Mesh3D},
        {L".wrl", L"VRML 3D World", L".WRL", L"VRML 3D Preview Handler", CLSID_WrlThumbnailProvider,
         CLSID_WrlPreviewHandler, ST_HANDLERS(WrlThumb, WrlPrev), false, FormatCategory::Mesh3D},
        {L".odt", L"OpenDocument Text", L".ODT", L"OpenDocument Text Preview Handler", CLSID_ZipDocThumbnailProvider,
         CLSID_ZipDocPreviewHandler, ST_HANDLERS(ZipDocThumb, ZipDocPrev), false, FormatCategory::Document},
        {L".ods", L"OpenDocument Spreadsheet", L".ODS", L"OpenDocument Spreadsheet Preview Handler",
         CLSID_ZipDocThumbnailProvider, CLSID_ZipDocPreviewHandler, ST_HANDLERS(ZipDocThumb, ZipDocPrev), false,
         FormatCategory::Document},
        {L".odp", L"OpenDocument Presentation", L".ODP", L"OpenDocument Presentation Preview Handler",
         CLSID_ZipDocThumbnailProvider, CLSID_ZipDocPreviewHandler, ST_HANDLERS(ZipDocThumb, ZipDocPrev), false,
         FormatCategory::Document},
        {L".odg", L"OpenDocument Graphic", L".ODG", L"OpenDocument Graphic Preview Handler",
         CLSID_ZipDocThumbnailProvider, CLSID_ZipDocPreviewHandler, ST_HANDLERS(ZipDocThumb, ZipDocPrev), false,
         FormatCategory::Document},
        {L".ott", L"OpenDocument Text Template", L".OTT", L"OpenDocument Text Template Preview Handler",
         CLSID_ZipDocThumbnailProvider, CLSID_ZipDocPreviewHandler, ST_HANDLERS(ZipDocThumb, ZipDocPrev), false,
         FormatCategory::Document},
        {L".ots", L"OpenDocument Spreadsheet Template", L".OTS", L"OpenDocument Spreadsheet Template Preview Handler",
         CLSID_ZipDocThumbnailProvider, CLSID_ZipDocPreviewHandler, ST_HANDLERS(ZipDocThumb, ZipDocPrev), false,
         FormatCategory::Document},
        {L".otp", L"OpenDocument Presentation Template", L".OTP", L"OpenDocument Presentation Template Preview Handler",
         CLSID_ZipDocThumbnailProvider, CLSID_ZipDocPreviewHandler, ST_HANDLERS(ZipDocThumb, ZipDocPrev), false,
         FormatCategory::Document},
        {L".otg", L"OpenDocument Graphic Template", L".OTG", L"OpenDocument Graphic Template Preview Handler",
         CLSID_ZipDocThumbnailProvider, CLSID_ZipDocPreviewHandler, ST_HANDLERS(ZipDocThumb, ZipDocPrev), false,
         FormatCategory::Document},
        {L".ora", L"OpenRaster Image", L".ORA", L"OpenRaster Preview Handler", CLSID_ZipDocThumbnailProvider,
         CLSID_ZipDocPreviewHandler, ST_HANDLERS(ZipDocThumb, ZipDocPrev), false, FormatCategory::Media},
        {L".docx", L"Microsoft Word Document", L".DOCX", L"Microsoft Word Preview Handler",
         CLSID_ZipDocThumbnailProvider, CLSID_ZipDocPreviewHandler, ST_HANDLERS(ZipDocThumb, ZipDocPrev), false,
         FormatCategory::Document},
        {L".xlsx", L"Microsoft Excel Spreadsheet", L".XLSX", L"Microsoft Excel Preview Handler",
         CLSID_ZipDocThumbnailProvider, CLSID_ZipDocPreviewHandler, ST_HANDLERS(ZipDocThumb, ZipDocPrev), false,
         FormatCategory::Document},
        {L".pptx", L"Microsoft PowerPoint Presentation", L".PPTX", L"Microsoft PowerPoint Preview Handler",
         CLSID_ZipDocThumbnailProvider, CLSID_ZipDocPreviewHandler, ST_HANDLERS(ZipDocThumb, ZipDocPrev), false,
         FormatCategory::Document},
        {L".ppt", L"Microsoft PowerPoint 97-2003 Presentation", L".PPT", L"Microsoft PowerPoint Preview Handler",
         CLSID_ZipDocThumbnailProvider, CLSID_ZipDocPreviewHandler, ST_HANDLERS(ZipDocThumb, ZipDocPrev), false,
         FormatCategory::Document},
        {L".dotx", L"Microsoft Word Template", L".DOTX", L"Microsoft Word Template Preview Handler",
         CLSID_ZipDocThumbnailProvider, CLSID_ZipDocPreviewHandler, ST_HANDLERS(ZipDocThumb, ZipDocPrev), false,
         FormatCategory::Document},
        {L".xltx", L"Microsoft Excel Template", L".XLTX", L"Microsoft Excel Template Preview Handler",
         CLSID_ZipDocThumbnailProvider, CLSID_ZipDocPreviewHandler, ST_HANDLERS(ZipDocThumb, ZipDocPrev), false,
         FormatCategory::Document},
        {L".potx", L"Microsoft PowerPoint Template", L".POTX", L"Microsoft PowerPoint Template Preview Handler",
         CLSID_ZipDocThumbnailProvider, CLSID_ZipDocPreviewHandler, ST_HANDLERS(ZipDocThumb, ZipDocPrev), false,
         FormatCategory::Document},
        {L".vsdx", L"Microsoft Visio Drawing", L".VSDX", L"Microsoft Visio Preview Handler",
         CLSID_ZipDocThumbnailProvider, CLSID_ZipDocPreviewHandler, ST_HANDLERS(ZipDocThumb, ZipDocPrev), false,
         FormatCategory::Document},
        {L".vsdm", L"Microsoft Visio Macro Drawing", L".VSDM", L"Microsoft Visio Macro Preview Handler",
         CLSID_VsdmThumbnailProvider, CLSID_VsdmPreviewHandler, ST_HANDLERS(ZipDocThumb, ZipDocPrev), false,
         FormatCategory::Document},
        {L".xps", L"XML Paper Specification", L".XPS", L"XPS Document Preview Handler", CLSID_ZipDocThumbnailProvider,
         CLSID_ZipDocPreviewHandler, ST_HANDLERS(ZipDocThumb, ZipDocPrev), false, FormatCategory::Document},
        {L".oxps", L"Open XML Paper Specification", L".OXPS", L"OpenXPS Document Preview Handler",
         CLSID_ZipDocThumbnailProvider, CLSID_ZipDocPreviewHandler, ST_HANDLERS(ZipDocThumb, ZipDocPrev), false,
         FormatCategory::Document},
        {L".xmind", L"XMind Mind Map", L".XMIND", L"XMind Preview Handler", CLSID_ZipDocThumbnailProvider,
         CLSID_ZipDocPreviewHandler, ST_HANDLERS(ZipDocThumb, ZipDocPrev), false, FormatCategory::Document},
        {L".sketch", L"Sketch Design File", L".SKETCH", L"Sketch Design Preview Handler", CLSID_ZipDocThumbnailProvider,
         CLSID_ZipDocPreviewHandler, ST_HANDLERS(ZipDocThumb, ZipDocPrev), false, FormatCategory::Vector},
        {L".fig", L"Figma Design File", L".FIG", L"Figma Preview Handler", CLSID_ZipDocThumbnailProvider,
         CLSID_ZipDocPreviewHandler, ST_HANDLERS(ZipDocThumb, ZipDocPrev), false, FormatCategory::Vector},
        {L".xd", L"Adobe XD Project", L".XD", L"Adobe XD Preview Handler", CLSID_ZipDocThumbnailProvider,
         CLSID_ZipDocPreviewHandler, ST_HANDLERS(ZipDocThumb, ZipDocPrev), false, FormatCategory::Vector},
        {L".pages", L"Apple Pages Document", L".PAGES", L"Apple Pages Preview Handler", CLSID_ZipDocThumbnailProvider,
         CLSID_ZipDocPreviewHandler, ST_HANDLERS(ZipDocThumb, ZipDocPrev), false, FormatCategory::Document},
        {L".numbers", L"Apple Numbers Spreadsheet", L".NUMBERS", L"Apple Numbers Preview Handler",
         CLSID_ZipDocThumbnailProvider, CLSID_ZipDocPreviewHandler, ST_HANDLERS(ZipDocThumb, ZipDocPrev), false,
         FormatCategory::Document},
        {L".key", L"Apple Keynote Presentation", L".KEY", L"Apple Keynote Preview Handler",
         CLSID_ZipDocThumbnailProvider, CLSID_ZipDocPreviewHandler, ST_HANDLERS(ZipDocThumb, ZipDocPrev), false,
         FormatCategory::Document},
        {L".lxf", L"LEGO Digital Designer Model", L".LXF", L"LEGO Digital Designer Preview Handler",
         CLSID_ZipDocThumbnailProvider, CLSID_ZipDocPreviewHandler, ST_HANDLERS(ZipDocThumb, ZipDocPrev), false,
         FormatCategory::Mesh3D},
        {L".tilt", L"Tilt Brush Artwork", L".TILT", L"Tilt Brush Preview Handler", CLSID_ZipDocThumbnailProvider,
         CLSID_ZipDocPreviewHandler, ST_HANDLERS(ZipDocThumb, ZipDocPrev), false, FormatCategory::Mesh3D},
        {L".sbsar", L"Substance Archive", L".SBSAR", L"Substance Material Preview Handler",
         CLSID_SbsarThumbnailProvider, CLSID_SbsarPreviewHandler, ST_HANDLERS(SbsarThumb, SbsarPrev), true,
         FormatCategory::Mesh3D},
        {L".ufp", L"Ultimaker Format Package", L".UFP", L"Ultimaker Package Preview Handler",
         CLSID_ZipDocThumbnailProvider, CLSID_ZipDocPreviewHandler, ST_HANDLERS(ZipDocThumb, ZipDocPrev), false,
         FormatCategory::Cnc},
        {L".sl1", L"Prusa SLA 3D Print File", L".SL1", L"Prusa SLA Preview Handler", CLSID_ZipDocThumbnailProvider,
         CLSID_ZipDocPreviewHandler, ST_HANDLERS(ZipDocThumb, ZipDocPrev), false, FormatCategory::Cnc},
        {L".sl1s", L"Prusa SLA 3D Print File", L".SL1S", L"Prusa SLA Preview Handler", CLSID_ZipDocThumbnailProvider,
         CLSID_ZipDocPreviewHandler, ST_HANDLERS(ZipDocThumb, ZipDocPrev), false, FormatCategory::Cnc},
        {L".makerbot", L"MakerBot 3D Print File", L".MAKERBOT", L"MakerBot Preview Handler",
         CLSID_ZipDocThumbnailProvider, CLSID_ZipDocPreviewHandler, ST_HANDLERS(ZipDocThumb, ZipDocPrev), false,
         FormatCategory::Cnc},
        {L".rvt", L"Revit Project", L".RVT", L"Revit Project Preview Handler", CLSID_RvtThumbnailProvider,
         CLSID_RvtPreviewHandler, ST_HANDLERS(RfaThumb, RfaPrev), false, FormatCategory::Cad},
        {L".rte", L"Revit Template", L".RTE", L"Revit Template Preview Handler", CLSID_RvtThumbnailProvider,
         CLSID_RvtPreviewHandler, ST_HANDLERS(RfaThumb, RfaPrev), false, FormatCategory::Cad},
        {L".rft", L"Revit Family Template", L".RFT", L"Revit Family Template Preview Handler",
         CLSID_RvtThumbnailProvider, CLSID_RvtPreviewHandler, ST_HANDLERS(RfaThumb, RfaPrev), false,
         FormatCategory::Cad},
        {L".slddrw", L"SolidWorks Drawing", L".SLDDRW", L"SolidWorks Drawing Preview Handler",
         CLSID_SlddrwThumbnailProvider, CLSID_SlddrwPreviewHandler, ST_HANDLERS(SldprtThumb, SldprtPrev), false,
         FormatCategory::Cad},
        {L".sldlfp", L"SolidWorks Library Feature", L".SLDLFP", L"SolidWorks Library Feature Preview Handler",
         CLSID_SlddrwThumbnailProvider, CLSID_SlddrwPreviewHandler, ST_HANDLERS(SldprtThumb, SldprtPrev), false,
         FormatCategory::Cad},
        {L".idw", L"Autodesk Inventor Drawing", L".IDW", L"Inventor Drawing Preview Handler",
         CLSID_IdwThumbnailProvider, CLSID_IdwPreviewHandler, ST_HANDLERS(IptThumb, IptPrev), false,
         FormatCategory::Cad},
        {L".ipn", L"Autodesk Inventor Presentation", L".IPN", L"Inventor Presentation Preview Handler",
         CLSID_IdwThumbnailProvider, CLSID_IdwPreviewHandler, ST_HANDLERS(IptThumb, IptPrev), false,
         FormatCategory::Cad},
        {L".par", L"Solid Edge Part", L".PAR", L"Solid Edge Part Preview Handler", CLSID_SolidEdgeThumbnailProvider,
         CLSID_SolidEdgePreviewHandler, ST_HANDLERS(ZipDocThumb, ZipDocPrev), false, FormatCategory::Cad},
        {L".psm", L"Solid Edge Sheet Metal", L".PSM", L"Solid Edge Sheet Metal Preview Handler",
         CLSID_SolidEdgeThumbnailProvider, CLSID_SolidEdgePreviewHandler, ST_HANDLERS(ZipDocThumb, ZipDocPrev), false,
         FormatCategory::Cad},
        {L".asm", L"Solid Edge Assembly", L".ASM", L"Solid Edge Assembly Preview Handler",
         CLSID_SolidEdgeThumbnailProvider, CLSID_SolidEdgePreviewHandler, ST_HANDLERS(ZipDocThumb, ZipDocPrev), false,
         FormatCategory::Cad},
        {L".dft", L"Solid Edge Draft", L".DFT", L"Solid Edge Draft Preview Handler", CLSID_SolidEdgeThumbnailProvider,
         CLSID_SolidEdgePreviewHandler, ST_HANDLERS(ZipDocThumb, ZipDocPrev), false, FormatCategory::Cad},
        {L".catpart", L"CATIA V5 Part", L".CATPART", L"CATIA V5 Part Preview Handler", CLSID_CatiaThumbnailProvider,
         CLSID_CatiaPreviewHandler, ST_HANDLERS(RfaThumb, RfaPrev), false, FormatCategory::Cad},
        {L".catproduct", L"CATIA V5 Product", L".CATPRODUCT", L"CATIA V5 Product Preview Handler",
         CLSID_CatiaThumbnailProvider, CLSID_CatiaPreviewHandler, ST_HANDLERS(RfaThumb, RfaPrev), false,
         FormatCategory::Cad},
        {L".catdrawing", L"CATIA V5 Drawing", L".CATDRAWING", L"CATIA V5 Drawing Preview Handler",
         CLSID_CatiaThumbnailProvider, CLSID_CatiaPreviewHandler, ST_HANDLERS(RfaThumb, RfaPrev), false,
         FormatCategory::Cad},
        {L".dwt", L"AutoCAD Drawing Template", L".DWT", L"AutoCAD Drawing Template Preview Handler",
         CLSID_DwgThumbnailProvider, CLSID_DwgPreviewHandler, ST_HANDLERS(DwgThumb, DwgPrev), false,
         FormatCategory::Cad},
        {L".ctb", L"ChituBox Resin 3D File", L".CTB", L"Resin 3D Preview Handler", CLSID_ResinThumbnailProvider,
         CLSID_ResinPreviewHandler, ST_HANDLERS(ResinThumb, ResinPrev), false, FormatCategory::Cnc},
        {L".cbddlp", L"ChituBox Resin 3D File", L".CBDDLP", L"Resin 3D Preview Handler", CLSID_ResinThumbnailProvider,
         CLSID_ResinPreviewHandler, ST_HANDLERS(ResinThumb, ResinPrev), false, FormatCategory::Cnc},
        {L".photon", L"Anycubic Photon 3D File", L".PHOTON", L"Photon Resin 3D Preview Handler",
         CLSID_ResinThumbnailProvider, CLSID_ResinPreviewHandler, ST_HANDLERS(ResinThumb, ResinPrev), false,
         FormatCategory::Cnc},
        {L".pwmx", L"Anycubic Mono X 3D File", L".PWMX", L"Anycubic Mono X Preview Handler",
         CLSID_ResinThumbnailProvider, CLSID_ResinPreviewHandler, ST_HANDLERS(ResinThumb, ResinPrev), false,
         FormatCategory::Cnc},
        {L".pwma", L"Anycubic SLA 3D File", L".PWMA", L"Anycubic SLA Preview Handler", CLSID_ResinThumbnailProvider,
         CLSID_ResinPreviewHandler, ST_HANDLERS(ResinThumb, ResinPrev), false, FormatCategory::Cnc},
        {L".pws", L"Anycubic Photon S 3D File", L".PWS", L"Anycubic Photon S Preview Handler",
         CLSID_ResinThumbnailProvider, CLSID_ResinPreviewHandler, ST_HANDLERS(ResinThumb, ResinPrev), false,
         FormatCategory::Cnc},
        {L".goo", L"Elegoo Resin 3D File", L".GOO", L"Elegoo Resin 3D Preview Handler", CLSID_ResinThumbnailProvider,
         CLSID_ResinPreviewHandler, ST_HANDLERS(ResinThumb, ResinPrev), false, FormatCategory::Cnc},
        {L".lbrn", L"LightBurn Project", L".LBRN", L"LightBurn Project Preview Handler",
         CLSID_LightBurnThumbnailProvider, CLSID_LightBurnPreviewHandler, ST_HANDLERS(LightBurnThumb, LightBurnPrev),
         false, FormatCategory::Cnc},
        {L".lbrn2", L"LightBurn Project v2", L".LBRN2", L"LightBurn Project Preview Handler",
         CLSID_LightBurnThumbnailProvider, CLSID_LightBurnPreviewHandler, ST_HANDLERS(LightBurnThumb, LightBurnPrev),
         false, FormatCategory::Cnc},
        {L".crv", L"Vectric VCarve Project", L".CRV", L"Vectric VCarve Preview Handler", CLSID_VectricThumbnailProvider,
         CLSID_VectricPreviewHandler, ST_HANDLERS(VectricThumb, VectricPrev), false, FormatCategory::Cnc},
        {L".crv3d", L"Vectric Aspire 3D Project", L".CRV3D", L"Vectric Aspire 3D Preview Handler",
         CLSID_VectricThumbnailProvider, CLSID_VectricPreviewHandler, ST_HANDLERS(VectricThumb, VectricPrev), false,
         FormatCategory::Cnc},
        {L".afdesign", L"Affinity Designer Document", L".AFDESIGN", L"Affinity Designer Preview Handler",
         CLSID_AffinityThumbnailProvider, CLSID_AffinityPreviewHandler, ST_HANDLERS(AffinityThumb, AffinityPrev), false,
         FormatCategory::Vector},
        {L".afphoto", L"Affinity Photo Document", L".AFPHOTO", L"Affinity Photo Preview Handler",
         CLSID_AffinityThumbnailProvider, CLSID_AffinityPreviewHandler, ST_HANDLERS(AffinityThumb, AffinityPrev), false,
         FormatCategory::Vector},
        {L".afpub", L"Affinity Publisher Document", L".AFPUB", L"Affinity Publisher Preview Handler",
         CLSID_AffinityThumbnailProvider, CLSID_AffinityPreviewHandler, ST_HANDLERS(AffinityThumb, AffinityPrev), false,
         FormatCategory::Vector},
        {L".clip", L"Clip Studio Paint Document", L".CLIP", L"Clip Studio Paint Preview Handler",
         CLSID_ClipThumbnailProvider, CLSID_ClipPreviewHandler, ST_HANDLERS(ClipThumb, ClipPrev), false,
         FormatCategory::Vector},
        {L".pdn", L"Paint.NET Image Document", L".PDN", L"Paint.NET Preview Handler", CLSID_PdnThumbnailProvider,
         CLSID_PdnPreviewHandler, ST_HANDLERS(PdnThumb, PdnPrev), false, FormatCategory::Vector},
        {L".crw", L"Canon Raw CIFF Image", L".CRW", L"Canon Raw CIFF Preview Handler", CLSID_NULL,
         CLSID_CrwPreviewHandler, ST_HANDLERS(CameraRawThumb, CameraRawPrev), false, FormatCategory::Raw},
        {L".srw", L"Samsung Raw Image", L".SRW", L"Samsung Raw Preview Handler", CLSID_NULL, CLSID_SrwPreviewHandler,
         ST_HANDLERS(CameraRawThumb, CameraRawPrev), false, FormatCategory::Raw},
        {L".3fr", L"Hasselblad Raw Image", L".3FR", L"Hasselblad Raw Preview Handler", CLSID_NULL,
         CLSID_ThreeFrPreviewHandler, ST_HANDLERS(CameraRawThumb, CameraRawPrev), false, FormatCategory::Raw},
        {L".iiq", L"Phase One Raw Image", L".IIQ", L"Phase One Raw Preview Handler", CLSID_NULL,
         CLSID_IiqPreviewHandler, ST_HANDLERS(CameraRawThumb, CameraRawPrev), false, FormatCategory::Raw},
        {L".x3f", L"Sigma Raw Image", L".X3F", L"Sigma Raw Preview Handler", CLSID_X3fThumbnailProvider,
         CLSID_X3fPreviewHandler, ST_HANDLERS(CameraRawThumb, CameraRawPrev), false, FormatCategory::Raw},
        {L".mrw", L"Minolta Raw Image", L".MRW", L"Minolta Raw Preview Handler", CLSID_NULL, CLSID_MrwPreviewHandler,
         ST_HANDLERS(CameraRawThumb, CameraRawPrev), false, FormatCategory::Raw},
        {L".kdc", L"Kodak Raw Image", L".KDC", L"Kodak Raw Preview Handler", CLSID_KdcThumbnailProvider,
         CLSID_KdcPreviewHandler, ST_HANDLERS(CameraRawThumb, CameraRawPrev), false, FormatCategory::Raw},
        {L".dcr", L"Kodak Digital Camera Raw", L".DCR", L"Kodak Raw Preview Handler", CLSID_NULL,
         CLSID_DcrPreviewHandler, ST_HANDLERS(CameraRawThumb, CameraRawPrev), false, FormatCategory::Raw},
        {L".erf", L"Epson Raw Image", L".ERF", L"Epson Raw Preview Handler", CLSID_NULL, CLSID_ErfPreviewHandler,
         ST_HANDLERS(CameraRawThumb, CameraRawPrev), false, FormatCategory::Raw},
        {L".mef", L"Mamiya Raw Image", L".MEF", L"Mamiya Raw Preview Handler", CLSID_NULL, CLSID_MefPreviewHandler,
         ST_HANDLERS(CameraRawThumb, CameraRawPrev), false, FormatCategory::Raw},
        {L".mos", L"Leaf Raw Image", L".MOS", L"Leaf Raw Preview Handler", CLSID_NULL, CLSID_MosPreviewHandler,
         ST_HANDLERS(CameraRawThumb, CameraRawPrev), false, FormatCategory::Raw},
        {L".nrw", L"Nikon Coolpix Raw", L".NRW", L"Nikon Coolpix Raw Preview Handler", CLSID_NULL,
         CLSID_NrwPreviewHandler, ST_HANDLERS(CameraRawThumb, CameraRawPrev), false, FormatCategory::Raw},
        {L".sr2", L"Sony Raw Image v2", L".SR2", L"Sony Raw v2 Preview Handler", CLSID_NULL, CLSID_Sr2PreviewHandler,
         ST_HANDLERS(CameraRawThumb, CameraRawPrev), false, FormatCategory::Raw},
        {L".srf", L"Sony Raw Format", L".SRF", L"Sony Raw Preview Handler", CLSID_NULL, CLSID_SrfPreviewHandler,
         ST_HANDLERS(CameraRawThumb, CameraRawPrev), false, FormatCategory::Raw},
        {L".rwl", L"Leica Raw Image", L".RWL", L"Leica Raw Preview Handler", CLSID_NULL, CLSID_RwlPreviewHandler,
         ST_HANDLERS(CameraRawThumb, CameraRawPrev), false, FormatCategory::Raw},
        {L".gpr", L"GoPro Raw Image", L".GPR", L"GoPro Raw Preview Handler", CLSID_GprThumbnailProvider,
         CLSID_GprPreviewHandler, ST_HANDLERS(CameraRawThumb, CameraRawPrev), false, FormatCategory::Raw},
        {L".fff", L"Imacon/Hasselblad Raw Image", L".FFF", L"Hasselblad Raw Preview Handler", CLSID_NULL,
         CLSID_FffPreviewHandler, ST_HANDLERS(CameraRawThumb, CameraRawPrev), false, FormatCategory::Raw},
        {L".wfp", L"Wondershare Filmora Project", L".WFP", L"Wondershare Filmora Preview Handler",
         CLSID_WfpThumbnailProvider, CLSID_WfpPreviewHandler, ST_HANDLERS(ZipDocThumb, ZipDocPrev), false,
         FormatCategory::Media},
        {L".csv", L"Comma-Separated Values Table", L".CSV", L"CSV Table Preview Handler", CLSID_NULL,
         CLSID_CsvPreviewHandler, ST_HANDLERS(nullptr, CsvPrev), false, FormatCategory::Table},
        {L".tsv", L"Tab-Separated Values Table", L".TSV", L"TSV Table Preview Handler", CLSID_NULL,
         CLSID_TsvPreviewHandler, ST_HANDLERS(nullptr, TsvPrev), false, FormatCategory::Table},
        // Markdown Formats (Preview ONLY - No Thumbnail)
        {L".md", L"Markdown Document", L".MD", L"Markdown Preview Handler", CLSID_NULL, CLSID_MarkdownPreviewHandler,
         ST_HANDLERS(nullptr, MarkdownPrev), true, FormatCategory::Document},
        {L".markdown", L"Markdown Document", L".MARKDOWN", L"Markdown Preview Handler", CLSID_NULL,
         CLSID_MarkdownPreviewHandler, ST_HANDLERS(nullptr, MarkdownPrev), true, FormatCategory::Document},
        {L".mdown", L"Markdown Document", L".MDOWN", L"Markdown Preview Handler", CLSID_NULL,
         CLSID_MarkdownPreviewHandler, ST_HANDLERS(nullptr, MarkdownPrev), true, FormatCategory::Document},
        {L".mkd", L"Markdown Document", L".MKD", L"Markdown Preview Handler", CLSID_NULL, CLSID_MarkdownPreviewHandler,
         ST_HANDLERS(nullptr, MarkdownPrev), true, FormatCategory::Document},
        {L".mkdn", L"Markdown Document", L".MKDN", L"Markdown Preview Handler", CLSID_NULL,
         CLSID_MarkdownPreviewHandler, ST_HANDLERS(nullptr, MarkdownPrev), true, FormatCategory::Document},
        {L".mdwn", L"Markdown Document", L".MDWN", L"Markdown Preview Handler", CLSID_NULL,
         CLSID_MarkdownPreviewHandler, ST_HANDLERS(nullptr, MarkdownPrev), true, FormatCategory::Document},
        {L".mdtxt", L"Markdown Document", L".MDTXT", L"Markdown Preview Handler", CLSID_NULL,
         CLSID_MarkdownPreviewHandler, ST_HANDLERS(nullptr, MarkdownPrev), true, FormatCategory::Document},
        {L".mdtext", L"Markdown Document", L".MDTEXT", L"Markdown Preview Handler", CLSID_NULL,
         CLSID_MarkdownPreviewHandler, ST_HANDLERS(nullptr, MarkdownPrev), true, FormatCategory::Document},
        {L".rmd", L"R Markdown Document", L".RMD", L"Markdown Preview Handler", CLSID_NULL,
         CLSID_MarkdownPreviewHandler, ST_HANDLERS(nullptr, MarkdownPrev), true, FormatCategory::Document}};
    return s_formats;
}

namespace {
const FormatDescriptor* GetCodePreviewDescriptor() {
    static const FormatDescriptor s_codePreviewDesc = {
        L"",      L"Source Code", L"CODE", L"Code Preview Handler", CLSID_NULL, CLSID_CodePreviewHandler, nullptr,
#ifndef SHELLTHUMBS_APP
        CodePrev,
#else
        nullptr,
#endif
        false};
    return &s_codePreviewDesc;
}

struct GuidHash {
    std::size_t operator()(const GUID& g) const noexcept {
        const auto* p = reinterpret_cast<const std::uint64_t*>(&g);
        return std::hash<std::uint64_t>{}(p[0]) ^ (std::hash<std::uint64_t>{}(p[1]) << 1);
    }
};

struct GuidEq {
    bool operator()(const GUID& a, const GUID& b) const noexcept { return InlineIsEqualGUID(a, b) != 0; }
};

struct ClsidEntry {
    const FormatDescriptor* desc;
    bool isThumbnail;
};

const std::unordered_map<GUID, ClsidEntry, GuidHash, GuidEq>& GetClsidIndex() {
    static const auto kIndex = []() {
        std::unordered_map<GUID, ClsidEntry, GuidHash, GuidEq> m;
        const auto& all = FormatRegistry::GetAllFormats();
        m.reserve(all.size() * 2 + 2);
        for (const auto& fmt : all) {
            if (!InlineIsEqualGUID(fmt.clsidThumbnail, CLSID_NULL)) {
                m.try_emplace(fmt.clsidThumbnail, ClsidEntry{&fmt, true});
            }
            if (!InlineIsEqualGUID(fmt.clsidPreview, CLSID_NULL)) {
                m.try_emplace(fmt.clsidPreview, ClsidEntry{&fmt, false});
            }
        }
        m.try_emplace(CLSID_CodePreviewHandler, ClsidEntry{GetCodePreviewDescriptor(), false});
        return m;
    }();
    return kIndex;
}

std::wstring LowerAscii(const wchar_t* s) {
    std::wstring out;
    if (!s) return out;
    for (; *s; ++s) {
        out.push_back(static_cast<wchar_t>(std::towlower(*s)));
    }
    return out;
}

const std::unordered_map<std::wstring, const FormatDescriptor*>& GetExtensionIndex() {
    static const auto kIndex = []() {
        const auto& all = FormatRegistry::GetAllFormats();
        std::unordered_map<std::wstring, const FormatDescriptor*> m;
        m.reserve(all.size());
        for (const auto& fmt : all) {
            m.try_emplace(LowerAscii(fmt.extension), &fmt);
        }
        return m;
    }();
    return kIndex;
}
} // namespace

const FormatDescriptor* FormatRegistry::FindByClsid(REFCLSID clsid, bool& isThumbnail) {
    const auto& idx = GetClsidIndex();
    if (auto it = idx.find(clsid); it != idx.end()) {
        isThumbnail = it->second.isThumbnail;
        return it->second.desc;
    }
    return nullptr;
}

const FormatDescriptor* FormatRegistry::FindByExtension(const wchar_t* ext) {
    if (!ext || !*ext) return nullptr;
    const auto& idx = GetExtensionIndex();
    if (auto it = idx.find(LowerAscii(ext)); it != idx.end()) {
        return it->second;
    }
    if (IsCodeExtension(ext)) {
        return GetCodePreviewDescriptor();
    }
    return nullptr;
}

} // namespace ShellThumbs
