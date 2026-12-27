#!/usr/bin/env python3
"""Check a release tag against the tree and describe the release it makes.

The tree declares its version in CMakeLists.txt: project(LayerC VERSION ...)
and LAYERC_PRERELEASE, which is empty or "preview.<n>". The tag must be exactly
v<version> or v<version>-<prerelease>. Both AppStream entries, the release
notes and the launcher channel must agree before anything is built.

A preview never moves the launcher feed: it shares its update sequence with the
final release of the same version, and the feed and installed launchers refuse
one sequence for two commits.
"""

from __future__ import annotations

import argparse
from dataclasses import dataclass
from pathlib import Path
import re
import sys
import xml.etree.ElementTree as ElementTree


_APP = "io.github.EnderKeera.LayerC"
_METAINFO = (
    f"packaging/flatpak/{_APP}.metainfo.xml",
    f"packaging/linux/{_APP}.editor.metainfo.xml",
)
_NOTES = "packaging/release-notes.md"
_NUMBER = r"(?:0|[1-9][0-9]*)"
_MAX_COMPONENT = 999


class ReleaseIdentityError(Exception):
    """The tag and the tree do not describe one publishable release."""


@dataclass(frozen=True)
class ReleaseIdentity:
    version: str
    prerelease: str
    sequence: int

    @property
    def name(self) -> str:
        return f"{self.version}-{self.prerelease}" if self.prerelease else self.version

    def outputs(self) -> str:
        preview = "true" if self.prerelease else "false"
        return f"name={self.name}\nprerelease={preview}\nsequence={self.sequence}\n"


def _only_match(pattern: str, text: str, what: str) -> str:
    matches = re.findall(pattern, text, flags=re.MULTILINE)
    if len(matches) != 1:
        raise ReleaseIdentityError(f"CMakeLists.txt must declare {what} exactly once")
    return matches[0]


def declared_identity(root: Path) -> ReleaseIdentity:
    cmake = (root / "CMakeLists.txt").read_text(encoding="utf-8")
    version = _only_match(r"^project\(LayerC VERSION (\S+) ", cmake, "the version")
    if not re.fullmatch(rf"{_NUMBER}\.{_NUMBER}\.{_NUMBER}", version):
        raise ReleaseIdentityError(f"{version} is not major.minor.patch")
    prerelease = _only_match(r'^set\(LAYERC_PRERELEASE "([^"]*)"\)', cmake, "LAYERC_PRERELEASE")
    if prerelease and not re.fullmatch(r"preview\.[1-9][0-9]*", prerelease):
        raise ReleaseIdentityError(f'"{prerelease}" is not empty or preview.<n>')
    major, minor, patch = (int(part) for part in version.split("."))
    if minor > _MAX_COMPONENT or patch > _MAX_COMPONENT:
        raise ReleaseIdentityError(f"{version} does not map to an update sequence")
    sequence = major * 1_000_000 + minor * 1_000 + patch
    if sequence == 0:
        raise ReleaseIdentityError(f"{version} does not map to an update sequence")
    return ReleaseIdentity(version, prerelease, sequence)


def _check_metainfo(root: Path, identity: ReleaseIdentity) -> None:
    expected = "development" if identity.prerelease else "stable"
    for relative in _METAINFO:
        document = ElementTree.parse(root / relative)
        entries = [
            entry
            for entry in document.iterfind("./releases/release")
            if entry.get("version") == identity.version
        ]
        if len(entries) != 1:
            raise ReleaseIdentityError(f"{relative} needs one {identity.version} release entry")
        # AppStream reads an entry without a type as stable.
        if entries[0].get("type", "stable") != expected:
            raise ReleaseIdentityError(
                f"{relative}: the {identity.version} entry must be type {expected}"
            )


def _check_notes(root: Path, identity: ReleaseIdentity) -> None:
    lines = (root / _NOTES).read_text(encoding="utf-8").splitlines()
    title = f"# LayerC {identity.name}"
    if not lines or lines[0].rstrip() != title:
        raise ReleaseIdentityError(f'{_NOTES} must start with "{title}"')


def _check_channel(root: Path, channel: str) -> None:
    cmake = (root / "CMakeLists.txt").read_text(encoding="utf-8")
    if f'set(LAYERC_UPDATE_CHANNEL "{channel}"' not in cmake:
        raise ReleaseIdentityError(f"CMake's update channel is not {channel}")


def check_release(root: Path, tag: str, channel: str) -> ReleaseIdentity:
    identity = declared_identity(root)
    if tag != f"v{identity.name}":
        raise ReleaseIdentityError(f"tag {tag} is not version {identity.name}")
    _check_metainfo(root, identity)
    _check_notes(root, identity)
    _check_channel(root, channel)
    return identity


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--root", type=Path, default=Path(__file__).parents[1])
    parser.add_argument("--tag", required=True)
    parser.add_argument("--channel", required=True)
    parser.add_argument("--output", type=Path, help="append key=value lines here")
    args = parser.parse_args()
    try:
        identity = check_release(args.root, args.tag, args.channel)
    except (ReleaseIdentityError, OSError, ElementTree.ParseError) as error:
        print(f"::error::{error}")
        return 1
    print(identity.outputs(), end="")
    if args.output:
        with args.output.open("a", encoding="utf-8", newline="\n") as stream:
            stream.write(identity.outputs())
    return 0


if __name__ == "__main__":
    sys.exit(main())
