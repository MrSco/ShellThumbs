#!/usr/bin/env python3
"""Verify format counts and extension coverage across FormatRegistry.cpp, docs, tests, and website formats.ts."""

import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
FORMATS_JSON = ROOT / "docs" / "formats.json"


def main() -> int:
    frc = (ROOT / "src/common/FormatRegistry.cpp").read_text(encoding="utf-8")
    table_block = frc.split("FormatRegistry::GetAllFormats()")[1].split("const FormatDescriptor* FormatRegistry::FindByClsid")[0]
    primary_exts = [e.lower() for e in re.findall(r'\{\s*L"(\.[^"]+)"', table_block)]

    ce = (ROOT / "src/common/CodeExtensions.h").read_text(encoding="utf-8")
    all_code = re.findall(r'L"(\.[^"]+)"', ce.split("GetCodeExtensionGroup")[0])

    print(f"FormatRegistry.cpp: {len(primary_exts)} primary formats")
    print(f"CodeExtensions.h:   {len(all_code)} code extensions")

    readme = (ROOT / "README.md").read_text(encoding="utf-8").lower()
    missing_readme = [e for e in primary_exts if e not in readme]
    print(f"README.md missing primary formats ({len(missing_readme)}): {missing_readme}")

    fmd = (ROOT / "docs/FORMATS.md").read_text(encoding="utf-8")
    fmd_rows = {e.lower() for e in re.findall(r"^\|\s*\*\*`(\.[^`]+)`\*\*", fmd, re.M)}
    missing_fmd = [e for e in primary_exts if e not in fmd_rows]
    print(f"docs/FORMATS.md missing primary formats ({len(missing_fmd)}): {missing_fmd}")

    fmd_lower = fmd.lower()
    missing_code_fmd = [e for e in all_code if f"`{e.lower()}`" not in fmd_lower]
    print(f"docs/FORMATS.md missing code extensions ({len(missing_code_fmd)}): {missing_code_fmd}")

    missing_json: list[str] = []
    if FORMATS_JSON.exists():
        import json

        data = json.loads(FORMATS_JSON.read_text(encoding="utf-8"))
        json_exts = {f["ext"].lower() for f in data.get("formats", [])}
        missing_json = [e for e in primary_exts if e not in json_exts]
        print(f"docs/formats.json missing primary formats ({len(missing_json)}): {missing_json}")

    # Verify CodeExtensions.h sorting and subset invariants
    code_errors: list[str] = []
    for arr_name in ("s_codeExtensions", "kShellExts", "kConfigExts"):
        m = re.search(rf"{arr_name}\[\]\s*=\s*\{{(.*?)\}};", ce, re.S)
        if not m:
            code_errors.append(f"Could not locate {arr_name}[] in CodeExtensions.h")
            continue
        items = re.findall(r'L"([^"]+)"', m.group(1))
        if items != sorted(items):
            code_errors.append(f"{arr_name}[] is not strictly sorted")
        if len(items) != len(set(items)):
            code_errors.append(f"{arr_name}[] contains duplicate entries")
        if arr_name != "s_codeExtensions":
            missing_sub = [x for x in items if x not in all_code]
            if missing_sub:
                code_errors.append(f"{arr_name}[] has entries absent from s_codeExtensions[]: {missing_sub}")
    if code_errors:
        print(f"CodeExtensions.h invariant errors ({len(code_errors)}): {code_errors}")

    # Verify Guids.h has no unused CLSID_* declarations
    guids_h = (ROOT / "src/common/Guids.h").read_text(encoding="utf-8")
    declared_clsids = re.findall(r"\b(CLSID_\w+)\b", guids_h)
    unused_clsids = [c for c in declared_clsids if c not in frc]
    if unused_clsids:
        print(f"Guids.h unused CLSIDs ({len(unused_clsids)}): {unused_clsids}")

    p_count = str(len(primary_exts))
    c_count = str(len(all_code))
    count_targets = [
        ("README.md", True, True),
        ("docs/FORMATS.md", True, True),
        ("docs/ARCHITECTURE.md", True, True),
        ("docs/BUILD_GUIDE.md", True, True),
        ("AGENTS.md", True, True),
        ("tests/test_app.cpp", True, True),
    ]
    count_mismatches: list[str] = []
    for rel, need_primary, need_code in count_targets:
        content = (ROOT / rel).read_text(encoding="utf-8")
        if need_primary and not re.search(rf"\b{re.escape(p_count)}\b", content):
            count_mismatches.append(f"{rel} (missing primary count {p_count})")
        if need_code and not re.search(rf"\b{re.escape(c_count)}\b", content):
            count_mismatches.append(f"{rel} (missing code count {c_count})")
    print(f"Count references out of sync ({len(count_mismatches)}): {count_mismatches}")

    if "--strict-docs" in sys.argv and (
        missing_readme or missing_fmd or missing_code_fmd or missing_json or code_errors or unused_clsids or count_mismatches
    ):
        return 1

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
