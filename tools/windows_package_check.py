#!/usr/bin/env python3
"""Check a built LayerC Windows ZIP before anything publishes it.

The package must hold exactly the shipped programs, so a retired or missing
editor fails the build, exactly the Visual C++ runtime they load, and the
license and third-party notices, all under one folder named after the ZIP. The import
tables decide which runtime the programs load: every library they name must be
packaged or part of Windows, and every packaged one must be used. Libraries
loaded by name at run time are not visible here. Exits non-zero on failure.
"""

from __future__ import annotations

import argparse
import struct
import sys
import zipfile
import zlib
from pathlib import Path

PROGRAMS = ("layerc.exe", "layercal.exe", "layerd.exe", "layere.exe", "layerw.exe")
RUNTIME = ("msvcp140.dll", "vcruntime140.dll", "vcruntime140_1.dll")
NOTICES = (
    "LICENSE",
    "LICENSE-EXCEPTION.txt",
    "THIRD_PARTY_NOTICES.md",
    "licenses/fltk/COPYING",
    "licenses/fltk/UPSTREAM.md",
    "licenses/miniz/LICENSE",
    "licenses/miniz/UPSTREAM.md",
)

# Libraries that every supported Windows has in System32. A name missing here
# fails the check, so a new redistributable (msvcp140_1.dll, concrt140.dll,
# libstdc++-6.dll) cannot pass as part of Windows. Add only what Windows 10
# installs itself.
SYSTEM_DLLS = frozenset(
    (
        "advapi32.dll",
        "bcrypt.dll",
        "comctl32.dll",
        "comdlg32.dll",
        "d3d11.dll",
        "dwmapi.dll",
        "dxgi.dll",
        "gdi32.dll",
        "gdiplus.dll",
        "hid.dll",
        "kernel32.dll",
        "ole32.dll",
        "oleaut32.dll",
        "shell32.dll",
        "ucrtbase.dll",
        "uiautomationcore.dll",
        "user32.dll",
        "uxtheme.dll",
        "winhttp.dll",
        "ws2_32.dll",
        "wtsapi32.dll",
        "xinput9_1_0.dll",
    )
)
# API sets, which Windows resolves itself; api-ms-win-crt-* is the Universal CRT.
SYSTEM_PREFIXES = ("api-ms-win-", "ext-ms-")

MAX_IMAGE_BYTES = 256 * 1024 * 1024
MAX_IMPORTS = 1024
MAX_NAME_BYTES = 260


class ImageError(ValueError):
    """The file is not a well-formed x64 Windows image."""


class _Image:
    """The parts of a PE32+ file that name the libraries it loads."""

    def __init__(self, data: bytes) -> None:
        self.data = data
        if data[:2] != b"MZ":
            raise ImageError("not a Windows program")
        (header,) = self._unpack("<I", 0x3C)
        if data[header : header + 4] != b"PE\0\0":
            raise ImageError("no PE header")
        machine, sections, optional_size = self._unpack("<HH12xH2x", header + 4)
        optional = header + 24
        (magic,) = self._unpack("<H", optional)
        if machine != 0x8664 or magic != 0x20B:
            raise ImageError("not an x64 image")
        if optional_size < 112:
            raise ImageError("truncated image")
        (count,) = self._unpack("<I", optional + 108)
        self._directories = optional + 112
        self._directory_count = min(count, (optional_size - 112) // 8)
        table = optional + optional_size
        self._sections = [
            self._unpack("<IIII", table + 40 * index + 8) for index in range(sections)
        ]

    def _unpack(self, layout: str, offset: int) -> tuple[int, ...]:
        try:
            return struct.unpack_from(layout, self.data, offset)
        except struct.error:
            raise ImageError("truncated image") from None

    def _offset(self, address: int) -> int:
        for _, start, size, offset in self._sections:
            if start <= address < start + size:
                return offset + address - start
        raise ImageError(f"address {address:#x} is outside the file")

    def _name(self, address: int) -> str:
        start = self._offset(address)
        raw, end, _ = self.data[start : start + MAX_NAME_BYTES + 1].partition(b"\0")
        if not raw or not end or not all(0x20 < byte < 0x7F for byte in raw):
            raise ImageError("unreadable library name")
        return raw.decode("ascii")

    def _descriptors(self, directory: int, layout: str) -> list[tuple[int, ...]]:
        if directory >= self._directory_count:
            return []
        address, _ = self._unpack("<II", self._directories + 8 * directory)
        if address == 0:
            return []
        found: list[tuple[int, ...]] = []
        while any(
            entry := self._unpack(
                layout, self._offset(address + struct.calcsize(layout) * len(found))
            )
        ):
            if len(found) == MAX_IMPORTS:
                raise ImageError("unterminated import table")
            found.append(entry)
        return found

    def imports(self) -> list[str]:
        names = {self._name(entry[3]).lower() for entry in self._descriptors(1, "<5I")}
        for entry in self._descriptors(13, "<8I"):
            # Bit 0 marks image-relative addresses, the only form x64 linkers write.
            if not entry[0] & 1:
                raise ImageError("unsupported delay-load table")
            names.add(self._name(entry[1]).lower())
        return sorted(names)


def image_imports(data: bytes) -> list[str]:
    """Lowercase names of the libraries an x64 program or library links,
    delay-loaded ones included. Raises ImageError for anything malformed."""
    return _Image(data).imports()


def is_system_library(name: str) -> bool:
    return name in SYSTEM_DLLS or name.startswith(SYSTEM_PREFIXES)


def import_failures(imports: dict[str, list[str]]) -> list[str]:
    """Checks the imports of each packaged file, keyed by lowercase name."""
    failures = [
        f"{name} needs {library}, which is neither packaged nor part of Windows"
        for name, libraries in sorted(imports.items())
        for library in libraries
        if library not in imports and not is_system_library(library)
    ]
    # Follow the programs, so libraries that only use each other do not count.
    pending = [name for name in imports if name.endswith(".exe")]
    used = set(pending)
    while pending:
        for library in imports[pending.pop()]:
            if library in imports and library not in used:
                used.add(library)
                pending.append(library)
    failures += [f"no packaged program uses {name}" for name in sorted(set(imports) - used)]
    return failures


def package_imports(package: Path) -> tuple[dict[str, list[str]], list[str]]:
    """The imports of the programs and libraries in the package folder, and why
    any of them could not be read. Windows does not search subfolders."""
    imports: dict[str, list[str]] = {}
    failures: list[str] = []
    with zipfile.ZipFile(package) as archive:
        for entry in archive.infolist():
            name = entry.filename.removeprefix(f"{package.stem}/").lower()
            if "/" in name or not name.endswith((".exe", ".dll")) or entry.file_size == 0:
                continue
            try:
                if entry.file_size > MAX_IMAGE_BYTES:
                    raise ImageError("too large to check")
                imports[name] = image_imports(archive.read(entry))
            # RuntimeError: an encrypted entry or an unsupported compression.
            except (ImageError, RuntimeError, EOFError, zipfile.BadZipFile, zlib.error) as error:
                failures.append(f"cannot read the imports of {name}: {error}")
    return imports, failures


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
            failures.append(
                f"{suffix} files are {', '.join(found) or 'missing'}; "
                f"expected {', '.join(expected)}"
            )
    empty = sorted(entry.filename for entry in files if entry.file_size == 0)
    if empty:
        failures.append(f"empty files: {', '.join(empty)}")
    missing = [notice for notice in NOTICES if notice not in names]
    if missing:
        failures.append(f"missing notices: {', '.join(missing)}")
    imports, unreadable = package_imports(package)
    # With a file unread, what the package lacks or carries for nothing is a guess.
    return failures + (unreadable or import_failures(imports))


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
        for name, libraries in sorted(package_imports(package)[0].items()):
            print(f"  {name}: {', '.join(libraries)}")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
