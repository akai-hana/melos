#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Verify public symbol coverage and release version metadata consistency."""

from datetime import date
from pathlib import Path
import re
import sys

IGNORED_HEADER_MACROS = {
    "MEL_H",
    "MEL_SCORE_H",
    "MEL_EFFECTS_H",
    "MEL_ECHEIA_H",
    "MEL_API",
    "MEL_SCORE_API",
    "MEL_EFFECTS_API",
    "MEL_ECHEIA_API",
    "MEL_BUILDING_SHARED",
    "MEL_CORE_BUILDING_SHARED",
    "MEL_SCORE_BUILDING_SHARED",
    "MEL_EFFECTS_BUILDING_SHARED",
    "MEL_ECHEIA_BUILDING_SHARED",
    "MEL_USING_SHARED",
}

MONTH_NAMES = (
    "January", "February", "March", "April", "May", "June",
    "July", "August", "September", "October", "November", "December",
)


def strip_comments(text: str) -> str:
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    return re.sub(r"//[^\n]*", "", text)


def check_version_metadata(root: Path) -> tuple[list[str], str, str]:
    errors: list[str] = []
    header_path = root / "include/mel.h"
    header = header_path.read_text(encoding="utf-8")

    def macro_int(name: str) -> int | None:
        match = re.search(rf"#define\s+{re.escape(name)}\s+(\d+)u?\b", header)
        return int(match.group(1)) if match else None

    major = macro_int("MEL_VERSION_MAJOR")
    minor = macro_int("MEL_VERSION_MINOR")
    patch = macro_int("MEL_VERSION_PATCH")
    abi = macro_int("MEL_ABI_VERSION")
    string_match = re.search(r'#define\s+MEL_VERSION_STRING\s+"([^"]+)"', header)
    header_version = string_match.group(1) if string_match else None
    if None in (major, minor, patch, abi) or header_version is None:
        errors.append("include/mel.h: incomplete MEL_VERSION/MEL_ABI macros")
        return errors, "unknown", "unknown"
    version = f"{major}.{minor}.{patch}"
    if header_version != version:
        errors.append(
            f"include/mel.h: MEL_VERSION_STRING {header_version!r} != {version!r}"
        )
    version_prefix = f"{major}.{minor}"

    def require_text(rel_path: str, needle: str) -> None:
        path = root / rel_path
        if not path.is_file():
            errors.append(f"{rel_path}: missing file")
            return
        if needle not in path.read_text(encoding="utf-8"):
            errors.append(f"{rel_path}: missing expected text {needle!r}")

    require_text("build.zig.zon", f'.version = "{version}"')
    require_text("README.md", f"**Release status:** version {version}")
    require_text("docs/VALIDATION.md", f"Melos {version}")
    require_text("docs/STABILITY.md", f"Melos {version}")
    require_text("docs/STABILITY.md", f"ABI version {abi}")

    for rel_path in ("README.md", "tests/consumer/CMakeLists.txt"):
        path = root / rel_path
        if not path.is_file():
            errors.append(f"{rel_path}: missing file")
            continue
        for match in re.finditer(
            r"find_package\(\s*melos\s+([0-9]+\.[0-9]+)", path.read_text(encoding="utf-8")
        ):
            if match.group(1) != version_prefix:
                errors.append(
                    f"{rel_path}: find_package version {match.group(1)} != "
                    f"{version_prefix}"
                )

    zig_test = root / "tests/mel_zig_test.zig"
    if not zig_test.is_file():
        errors.append("tests/mel_zig_test.zig: missing file")
    else:
        zig_text = zig_test.read_text(encoding="utf-8")
        if f'expectEqualStrings("{version}", melos.version_string)' not in zig_text:
            errors.append("tests/mel_zig_test.zig: stale version string expectation")
        if not re.search(rf"expectEqual\(@as\(u32,\s*{abi}\),\s*[^)]*\)", zig_text):
            errors.append("tests/mel_zig_test.zig: stale ABI expectation")

    changelog = (root / "CHANGELOG.md").read_text(encoding="utf-8")
    release_match = re.search(r"^##\s+(\S+)\s+-\s+(\d{4}-\d{2}-\d{2})\s*$", changelog, re.M)
    if not release_match:
        errors.append("CHANGELOG.md: missing top release heading with ISO date")
        release_date_text = date.today()
    else:
        if release_match.group(1) != version:
            errors.append(
                f"CHANGELOG.md: top release {release_match.group(1)!r} != {version!r}"
            )
        try:
            release_date_text = date.fromisoformat(release_match.group(2))
        except ValueError:
            errors.append(f"CHANGELOG.md: invalid release date {release_match.group(2)!r}")
            release_date_text = date.today()

    man_display_date = (
        f"{MONTH_NAMES[release_date_text.month - 1]} "
        f"{release_date_text.day}, {release_date_text.year}"
    )
    pages = sorted((root / "man").glob("*.3"))
    if not pages:
        errors.append("man: no man pages found")
    for page in pages:
        text = page.read_text(encoding="utf-8")
        rel = page.relative_to(root)
        if f".Os Melos {version}" not in text:
            errors.append(f"{rel}: missing .Os Melos {version}")
        if f".Dd {man_display_date}" not in text:
            errors.append(f"{rel}: missing .Dd {man_display_date}")
    mel_page = root / "man/mel.3"
    if mel_page.is_file():
        mel_text = mel_page.read_text(encoding="utf-8")
        expected = f"This release is version {version} with ABI version {abi}."
        if expected not in mel_text:
            errors.append(f"man/mel.3: missing version/ABI sentence {expected!r}")

    return errors, version, str(abi)


def main() -> int:
    root = Path(sys.argv[1] if len(sys.argv) > 1 else ".").resolve()
    headers = [
        root / "include/mel.h",
        root / "include/mel_score.h",
        root / "include/mel_effects.h",
        root / "integrations/echeia/mel_echeia.h",
    ]
    man_dir = root / "man"
    pages = sorted(man_dir.glob("*.3"))
    if not pages:
        print("docs coverage: no man pages found", file=sys.stderr)
        return 1
    man_text = "\n".join(page.read_text(encoding="utf-8") for page in pages)

    symbols = set()
    for header in headers:
        text = strip_comments(header.read_text(encoding="utf-8"))
        for match in re.finditer(r"\b(?:MEL|mel)_[A-Za-z0-9_]+\b", text):
            symbol = match.group(0)
            if symbol in IGNORED_HEADER_MACROS:
                continue
            symbols.add(symbol)

    missing = sorted(
        symbol for symbol in symbols
        if not re.search(r"(?<![A-Za-z0-9_])" + re.escape(symbol) + r"(?![A-Za-z0-9_])", man_text)
    )
    if missing:
        print("docs coverage: missing symbols from man pages:", file=sys.stderr)
        for symbol in missing:
            print(f"  {symbol}", file=sys.stderr)
        return 1

    version_errors, version, abi = check_version_metadata(root)
    if version_errors:
        print("version metadata: inconsistent release metadata:", file=sys.stderr)
        for error in version_errors:
            print(f"  {error}", file=sys.stderr)
        return 1

    print(
        f"docs coverage: {len(symbols)} public symbols covered; "
        f"version metadata consistent ({version}, ABI {abi})"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
