#!/usr/bin/env python3
"""Check, or with --fix apply, the formatting of LayerC's own C++ and Python.

Covers every tracked C and C++ file outside third_party with clang-format and
every tracked Python file outside third_party with ruff. Another formatter
version can format differently, so both must be the versions pinned in
tools/format-requirements.txt:

    python -m pip install --require-hashes -r tools/format-requirements.txt

Exits 1 when a file needs formatting and 2 when a formatter is unusable.
"""

from __future__ import annotations

import argparse
import re
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
REQUIREMENTS = ROOT / "tools" / "format-requirements.txt"
CPP_SUFFIXES = {".c", ".cpp", ".h", ".hpp"}
# Windows limits a command line to 32767 characters.
BATCH = 100


class ToolError(RuntimeError):
    """A formatter is missing or is not the pinned version."""


def pinned_version(name: str, requirements: str) -> str:
    match = re.search(rf"(?m)^{re.escape(name)}==([0-9.]+)", requirements)
    if match is None:
        raise ToolError(f"{name} is not pinned in {REQUIREMENTS.name}")
    return match[1]


def find_tool(name: str) -> str:
    """Prefer the copy installed beside this Python over one on PATH."""
    beside = shutil.which(name, path=str(Path(sys.executable).parent))
    found = beside or shutil.which(name)
    if found is None:
        raise ToolError(f"{name} is not installed; see {REQUIREMENTS.name}")
    want = pinned_version(name, REQUIREMENTS.read_text(encoding="utf-8"))
    output = subprocess.run([found, "--version"], capture_output=True, text=True, check=True).stdout
    match = re.search(r"\d+\.\d+\.\d+", output)
    if match is None or match[0] != want:
        raise ToolError(f"{name} must be {want}, found: {output.strip()}")
    return found


def split_sources(paths: list[str]) -> tuple[list[str], list[str]]:
    own = [path for path in paths if not path.startswith("third_party/")]
    cpp = [path for path in own if Path(path).suffix in CPP_SUFFIXES]
    python = [path for path in own if Path(path).suffix == ".py"]
    return cpp, python


def tracked_files() -> list[str]:
    listed = subprocess.run(["git", "ls-files", "-z"], cwd=ROOT, capture_output=True, check=True)
    names = listed.stdout.decode("utf-8").split("\0")
    return [name for name in names if name and (ROOT / name).is_file()]


def run_batches(command: list[str], files: list[str]) -> bool:
    clean = True
    for start in range(0, len(files), BATCH):
        batch = files[start : start + BATCH]
        clean &= subprocess.run([*command, *batch], cwd=ROOT).returncode == 0
    return clean


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--fix", action="store_true", help="rewrite the files instead of checking")
    fix = parser.parse_args().fix
    try:
        clang_format, ruff = find_tool("clang-format"), find_tool("ruff")
        cpp, python = split_sources(tracked_files())
        if not cpp or not python:
            raise ToolError("found no tracked sources to check")
    except (ToolError, OSError, subprocess.CalledProcessError) as error:
        print(f"check_format: {error}", file=sys.stderr)
        return 2
    cpp_mode = ["-i"] if fix else ["--dry-run", "--Werror"]
    clean = run_batches([clang_format, "--style=file", *cpp_mode], cpp)
    clean &= run_batches([ruff, "format", *([] if fix else ["--check"])], python)
    if not clean:
        print("check_format: run `python tools/check_format.py --fix`", file=sys.stderr)
        return 1
    print(f"check_format: {len(cpp)} C++ and {len(python)} Python files are formatted")
    return 0


if __name__ == "__main__":
    sys.exit(main())
