#!/usr/bin/env python3
"""Export all supported primary formats and code extensions from C++ sources to docs/formats.json."""

import json
import pathlib
import re

ROOT = pathlib.Path(__file__).resolve().parent.parent
OUT_PATH = ROOT / "docs" / "formats.json"

CATEGORY_MAP = {
    "Svg": ("design", "Design, Vectors & SVG", "Direct2D Vector"),
    "Vector": ("design", "Design, Vectors & SVG", "Direct2D / PostScript"),
    "Mesh3D": ("3d", "3D Models & Meshes", "Interactive 3D"),
    "Cad": ("cad", "CAD & Engineering", "CAD Parser"),
    "Cnc": ("cnc", "CNC & 3D Printing", "Toolpath Renderer"),
    "Media": ("photo", "Raster Images & Media", "Raster & Animation"),
    "Raw": ("raw", "Camera RAW", "Camera RAW"),
    "Document": ("docs", "Documents & Tabular", "Rich Document"),
    "Table": ("docs", "Documents & Tabular", "Tabular Grid"),
    "Font": ("font", "Typography & Fonts", "Font Waterfall"),
}


def extract_ext_set(ce_text: str, array_name: str) -> set[str]:
    m = re.search(rf"{re.escape(array_name)}\[\]\s*=\s*\{{(.*?)\}};", ce_text, re.S)
    if not m:
        return set()
    return {e.lower() for e in re.findall(r'L"(\.[^"]+)"', m.group(1))}


def main() -> int:
    frc = (ROOT / "src/common/FormatRegistry.cpp").read_text(encoding="utf-8")
    table_block = frc.split("FormatRegistry::GetAllFormats()")[1].split(
        "const FormatDescriptor* FormatRegistry::FindByClsid"
    )[0]

    pattern = re.compile(
        r'\{\s*L"(\.[^"]+)"\s*,\s*L"([^"]+)"\s*,\s*L"([^"]+)"\s*,\s*L"([^"]+)"\s*,\s*'
        r'([A-Za-z0-9_]+)\s*,\s*([A-Za-z0-9_]+)\s*,\s*ST_HANDLERS\([^)]+\)\s*,\s*'
        r'(?:true|false)(?:\s*/\*[^*]*\*/)?\s*,\s*FormatCategory::([A-Za-z0-9_]+)\s*\}'
    )

    formats = []
    for m in pattern.finditer(table_block):
        ext, name, badge, _handler, clsid_thumb, clsid_prev, cat_enum = m.groups()
        ext_low = ext.lower()
        cat, cat_name, engine = CATEGORY_MAP.get(cat_enum, ("docs", "Documents & Tabular", "Native Renderer"))
        has_thumb = clsid_thumb != "CLSID_NULL"
        has_prev = clsid_prev != "CLSID_NULL"
        formats.append(
            {
                "ext": ext_low,
                "name": name,
                "badge": badge,
                "category": cat,
                "categoryName": cat_name,
                "thumbnail": has_thumb,
                "preview": has_prev,
                "engine": engine,
                "description": f"{name} ({engine})",
                "thumbImg": f"/assets/renders/{ext_low}_thumb.png",
                "previewImg": f"/assets/previews/{ext_low}_preview.png",
            }
        )

    ce = (ROOT / "src/common/CodeExtensions.h").read_text(encoding="utf-8")
    raw_code_exts = [e.lower() for e in re.findall(r'L"(\.[^"]+)"', ce.split("GetCodeExtensionGroup")[0])]
    shell_set = extract_ext_set(ce, "kShellExts")
    config_set = extract_ext_set(ce, "kConfigExts")

    code_extensions = []
    for ext_low in raw_code_exts:
        if ext_low in shell_set:
            grp, grp_name = "shell", "Command & Shell Scripts"
        elif ext_low in config_set:
            grp, grp_name = "config", "Configuration & Data"
        else:
            grp, grp_name = "programming", "Programming Languages"
        code_extensions.append({"ext": ext_low, "group": grp, "groupName": grp_name})

    payload = {
        "primaryCount": len(formats),
        "codeCount": len(code_extensions),
        "formats": formats,
        "codeExtensions": code_extensions,
    }
    OUT_PATH.write_text(json.dumps(payload, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    print(f"Wrote {OUT_PATH} ({len(formats)} primary formats, {len(code_extensions)} code extensions)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
