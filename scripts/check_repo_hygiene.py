#!/usr/bin/env python3
"""CI policy & repository hygiene checks for ShellThumbs."""

import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent

FORBIDDEN_ROOT_EXTS = {".obj", ".ilk", ".pdb", ".exp", ".lib", ".exe", ".dll", ".msix"}
ALLOWED_ROOT_MD = {
    "README.md",
    "AGENTS.md",
    "CONTRIBUTING.md",
    "CODE_OF_CONDUCT.md",
    "SECURITY.md",
    "THIRD_PARTY_LICENSES.md",
    "THIRD_PARTY_NOTICES.md",
}
FORBIDDEN_SRC_VENDOR = {"tinyexr.h", "stb_image.h", "zstd.h", "ArtCAMBridge32_Binary.h", "AppLogo_Binary.h"}


def main() -> int:
    errors: list[str] = []

    root_agents = ROOT / "AGENTS.md"
    if not root_agents.exists():
        errors.append("AGENTS.md must exist in repository root.")

    for entry in ROOT.iterdir():
        if entry.is_file():
            if entry.suffix.lower() in FORBIDDEN_ROOT_EXTS:
                errors.append(f"Forbidden build artifact in repo root: {entry.name}")
            if entry.suffix.lower() == ".md" and entry.name not in ALLOWED_ROOT_MD:
                errors.append(f"Non-entrypoint markdown in repo root (move to docs/): {entry.name}")

    tests_dir = ROOT / "tests"
    if tests_dir.exists():
        for path in tests_dir.iterdir():
            if path.is_file() and path.suffix.lower() in FORBIDDEN_ROOT_EXTS:
                errors.append(f"Stray build artifact in tests/ (build into x64/Release/tests/): {path.name}")

    for path in (ROOT / "src").rglob("*"):
        if path.is_file() and path.name in FORBIDDEN_SRC_VENDOR:
            errors.append(f"Vendored/binary header must not live inside src/: {path.relative_to(ROOT)}")

    if (ROOT / "assets").exists():
        errors.append("Root assets/ folder is forbidden; src/assets/ is the sole source of truth.")

    if errors:
        for err in errors:
            print(f"[HYGIENE ERROR] {err}", file=sys.stderr)
        return 1

    print("Repository hygiene checks passed.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
