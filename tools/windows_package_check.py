#!/usr/bin/env python3
"""Check a built LayerC Windows ZIP before anything publishes it.

The package must hold exactly the shipped programs, so a retired or missing
editor fails the build, exactly the Visual C++ runtime they load, and the
third-party notices, all under one folder named after the ZIP. Exits non-zero
on failure.
"""

from __future__ import annotations

import argparse
import sys
import zipfile
from pathlib import Path

PROGRAMS = ("layerc.exe", "layercal.exe", "layerd.exe", "layere.exe", "layerw.exe")
RUNTIME = ("msvcp140.dll", "vcruntime140.dll", "vcruntime140_1.dll")
NOTICES = (
    "THIRD_PARTY_NOTICES.md",
    "licenses/fltk/COPYING",
    "licenses/fltk/UPSTREAM.md",
    "licenses/miniz/LICENSE",
    "licenses/miniz/UPSTREAM.md",
)


def check(package: Path) -> list[str]:
    failures: list[str] = []
    with zipfile.ZipFile(package) as archive:
        files = [entry for entry in archive.infolist() if not entry.is_dir()]
    root = f"{package.stem}/"
    outside = sorted(entry.filename for entry in files if not entry.filename.startswith(root))
    if outside:
        failures.append(f"files outside {root}: {', '.join(outside)}")
    names = [entry.filename.removeprefix(root) for entry in files]
    # Every depth counts: an executable in a subfolder still ships.
    for suffix, expected in ((".exe", PROGRAMS), (".dll", RUNTIME)):
        found = sorted(name for name in names if name.lower().endswith(suffix))
        if found != sorted(expected):
            failures.append(f"{suffix} files are {', '.join(found) or 'missing'}; "
                            f"expected {', '.join(expected)}")
    empty = sorted(entry.filename for entry in files if entry.file_size == 0)
    if empty:
        failures.append(f"empty files: {', '.join(empty)}")
    missing = [notice for notice in NOTICES if notice not in names]
    if missing:
        failures.append(f"missing notices: {', '.join(missing)}")
    return failures


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("package", type=Path)
    package = parser.parse_args().package
    try:
        failures = check(package)
    except (OSError, zipfile.BadZipFile) as error:
        failures = [str(error)]
    for failure in failures:
        print(f"error: {package.name}: {failure}", file=sys.stderr)
    if not failures:
        print(f"{package.name}: {', '.join(PROGRAMS + RUNTIME)}")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
