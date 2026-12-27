#!/usr/bin/env python3
"""Write the winget manifests of a final LayerC release from its Windows ZIP.

The hash and the paths inside the archive come from the ZIP itself, whose top
folder is named after the version. Only layerd.exe and layere.exe are listed:
winget owns the package folder, so layerc.exe has nothing to install or update
there. The programs find each other and their runtime beside their own path,
which a winget symlink would hide, so the manifest asks for the package folder
on PATH instead. Exits non-zero on failure.
"""

from __future__ import annotations

import argparse
import hashlib
import re
import sys
import zipfile
from pathlib import Path

PACKAGE = "EnderKeera.LayerC"
REPOSITORY = "https://github.com/EnderKeera/LayerC"
SCHEMA = "1.10.0"
COMMANDS = ("layerd", "layere")
FINAL_VERSION = re.compile(r"(0|[1-9]\d*)\.(0|[1-9]\d*)\.(0|[1-9]\d*)")


class ManifestError(ValueError):
    """The release cannot be described to winget."""


def package_folder(archive: Path, version: str) -> str:
    """The archive's one top folder, checked to hold the listed programs."""
    expected = f"LayerC-{version}-windows-x64"
    if archive.name != f"{expected}.zip":
        raise ManifestError(f"want {expected}.zip, got {archive.name}")
    try:
        with zipfile.ZipFile(archive) as package:
            names = set(package.namelist())
    except (OSError, zipfile.BadZipFile) as error:
        raise ManifestError(f"cannot read {archive.name}: {error}") from error
    for command in COMMANDS:
        if f"{expected}/{command}.exe" not in names:
            raise ManifestError(f"{archive.name} has no {expected}/{command}.exe")
    return expected


def manifests(archive: Path, version: str) -> dict[str, str]:
    """The three manifest files winget-pkgs wants, by file name."""
    if not FINAL_VERSION.fullmatch(version):
        raise ManifestError(f"{version!r} is not a final version")
    folder = package_folder(archive, version)
    digest = hashlib.sha256(archive.read_bytes()).hexdigest().upper()

    def document(kind: str, body: str) -> str:
        return (
            f"# yaml-language-server: $schema=https://aka.ms/winget-manifest.{kind}.{SCHEMA}"
            ".schema.json\n\n"
            f"PackageIdentifier: {PACKAGE}\n"
            f"PackageVersion: {version}\n"
            f"{body}"
            f"ManifestType: {kind}\n"
            f"ManifestVersion: {SCHEMA}\n"
        )

    nested = "".join(
        f"- RelativeFilePath: {folder}\\{command}.exe\n  PortableCommandAlias: {command}\n"
        for command in COMMANDS
    )
    commands = "".join(f"- {command}\n" for command in COMMANDS)
    return {
        f"{PACKAGE}.yaml": document("version", "DefaultLocale: en-US\n"),
        f"{PACKAGE}.installer.yaml": document(
            "installer",
            "Platform:\n- Windows.Desktop\n"
            "MinimumOSVersion: 10.0.19045.0\n"
            "InstallerType: zip\n"
            "NestedInstallerType: portable\n"
            f"NestedInstallerFiles:\n{nested}"
            f"Commands:\n{commands}"
            "ArchiveBinariesDependOnPath: true\n"
            "Installers:\n"
            "- Architecture: x64\n"
            f"  InstallerUrl: {REPOSITORY}/releases/download/v{version}/{archive.name}\n"
            f"  InstallerSha256: {digest}\n",
        ),
        f"{PACKAGE}.locale.en-US.yaml": document(
            "defaultLocale",
            "PackageLocale: en-US\n"
            "Publisher: EnderKeera\n"
            "PublisherUrl: https://github.com/EnderKeera\n"
            f"PublisherSupportUrl: {REPOSITORY}/issues\n"
            "PackageName: LayerC\n"
            f"PackageUrl: {REPOSITORY}\n"
            "License: GPL-3.0-or-later\n"
            f"LicenseUrl: {REPOSITORY}/blob/v{version}/LICENSE\n"
            "ShortDescription: Passive cooldown, timer and counter overlay with a profile editor\n"
            "Description: |-\n"
            "  LayerC shows click-through cooldown, timer, counter and indicator panels over games.\n"
            "  Run layere to edit profiles and layerd to show the overlay. LayerC never injects\n"
            "  input or code, reads game memory or needs administrator rights.\n"
            "Tags:\n- cooldown\n- games\n- overlay\n- timer\n"
            f"ReleaseNotesUrl: {REPOSITORY}/releases/tag/v{version}\n",
        ),
    }


def main(arguments: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("archive", type=Path, help="the published LayerC Windows ZIP")
    parser.add_argument("--version", required=True, help="the final version, for example 2.8.0")
    parser.add_argument("--output", type=Path, required=True, help="a new or empty folder")
    options = parser.parse_args(arguments)
    try:
        files = manifests(options.archive, options.version)
        options.output.mkdir(parents=True, exist_ok=True)
        if any(options.output.iterdir()):
            raise ManifestError(f"{options.output} is not empty")
        for name, text in files.items():
            (options.output / name).write_text(text, encoding="utf-8", newline="\n")
    except (ManifestError, OSError) as error:
        print(f"error: {error}", file=sys.stderr)
        return 1
    print(f"wrote {len(files)} manifests for {PACKAGE} {options.version}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
