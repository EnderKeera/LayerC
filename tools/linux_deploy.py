#!/usr/bin/env python3
"""Verify Linux CI/release packages, write build identities, and inspect LayerD status."""

from __future__ import annotations

import argparse
import hashlib
import importlib.util
import json
import re
import sys
from pathlib import Path

MODULE_PATH = Path(__file__).with_name("desktop_evidence.py")
SPEC = importlib.util.spec_from_file_location("desktop_evidence", MODULE_PATH)
if SPEC is None or SPEC.loader is None:
    raise ImportError(f"could not load desktop evidence validator from {MODULE_PATH}")
evidence = importlib.util.module_from_spec(SPEC)
sys.modules[SPEC.name] = evidence
SPEC.loader.exec_module(evidence)

CHECKSUM_LINE = re.compile(r"^([0-9a-f]{64}) [ *](.+)$")
RUN_ID = re.compile(r"^[1-9][0-9]*$")
PROVIDERS = ("windows", "monitors", "input", "overlay", "capture")


def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(65536), b""):
            digest.update(chunk)
    return digest.hexdigest()


def parse_sha256sums(path: Path) -> dict[str, str]:
    entries: dict[str, str] = {}
    for line_no, raw in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        if not raw:
            continue
        match = CHECKSUM_LINE.fullmatch(raw)
        if match is None:
            raise ValueError(f"SHA256SUMS line {line_no} is malformed")
        digest, raw_rel = match.group(1), match.group(2)
        if raw_rel.startswith("/") or "\\" in raw_rel:
            raise ValueError(f"SHA256SUMS line {line_no} uses an unsafe path: {raw_rel}")
        norm = raw_rel[2:] if raw_rel.startswith("./") else raw_rel
        parts = Path(norm).parts
        if not parts or ".." in parts:
            raise ValueError(f"SHA256SUMS line {line_no} uses an unsafe path: {raw_rel}")
        key = "/".join(parts)
        if key in entries:
            raise ValueError(f"SHA256SUMS has duplicate entry: {key}")
        entries[key] = digest
    if not entries:
        raise ValueError("SHA256SUMS is empty")
    return entries


def find_single_package(directory: Path, package_mode: str) -> Path:
    if package_mode == "flatpak":
        candidates = sorted(directory.glob("*.flatpak"))
    elif package_mode == "deb":
        candidates = sorted(directory.glob("layerc_*.deb"))
    else:
        raise ValueError(f"unsupported package mode: {package_mode}")
    files = [item for item in candidates if item.is_file()]
    if len(files) != 1:
        raise ValueError(
            f"expected exactly one {package_mode} package in {directory}, found {len(files)}"
        )
    return files[0]


def verify_ci_artifact(
    artifact_dir: Path,
    package_mode: str,
    run_id: str,
    artifact_name: str = "",
    commit: str | None = None,
    built_parents: list[str] | None = None,
) -> tuple[Path, dict]:
    if not RUN_ID.fullmatch(run_id):
        raise ValueError("CI run id must be a positive integer")
    if package_mode not in ("deb", "flatpak"):
        raise ValueError("package mode must be deb or flatpak")
    sums_path = artifact_dir / "SHA256SUMS"
    summary_path = artifact_dir / "summary.json"
    packages_dir = artifact_dir / "packages"
    for required in (sums_path, summary_path):
        if not required.is_file():
            raise ValueError(f"CI artifact is missing {required.name}")
    if not packages_dir.is_dir():
        raise ValueError("CI artifact is missing packages/ directory")

    checksums = parse_sha256sums(sums_path)
    package_path = find_single_package(packages_dir, package_mode)
    package_rel = f"packages/{package_path.name}"

    for rel, full in (("summary.json", summary_path), (package_rel, package_path)):
        expected = checksums.get(rel)
        if expected is None:
            raise ValueError(f"SHA256SUMS does not cover {rel}")
        actual = sha256_file(full)
        if actual != expected:
            raise ValueError(f"SHA-256 mismatch for {rel}: expected {expected}, got {actual}")

    summary = evidence.parse_report(summary_path.read_text(encoding="utf-8"))
    built_commit = summary.get("commit")
    if not evidence.matches(evidence.COMMIT, built_commit):
        raise ValueError("summary.json has an invalid commit SHA")
    if summary.get("sourceTreeClean") is not True:
        raise ValueError("CI artifact summary.json sourceTreeClean must be JSON true")

    automated = summary.get("automatedEvidence")
    if type(automated) is not dict:
        raise ValueError("summary.json is missing automatedEvidence")
    required_stages = ["overall", "flatpak" if package_mode == "flatpak" else "package"]
    for stage in required_stages:
        entry = automated.get(stage)
        status = entry.get("status") if type(entry) is dict else None
        if status != "pass":
            raise ValueError(f"CI artifact stage {stage!r} did not pass (status={status!r})")

    if commit is not None:
        normalized_commit = commit.lower()
        if not evidence.matches(evidence.COMMIT, normalized_commit):
            raise ValueError("requested commit must be 40 hex digits")
        if built_commit != normalized_commit and not evidence.merge_build_parents(
            normalized_commit, built_parents
        ):
            raise ValueError(
                f"CI artifact builtCommit ({built_commit}) does not match {normalized_commit} "
                "or its verified PR merge commit"
            )

    default_artifact = (
        "layerc-linux-flatpak-evidence"
        if package_mode == "flatpak"
        else "layerc-linux-debian-stable-evidence"
    )
    identity = {
        "schemaVersion": 1,
        "source": "ci-artifact",
        "runId": run_id,
        "commitSha": built_commit,
        "artifactName": artifact_name or default_artifact,
        "packageMode": package_mode,
        "packageFile": package_rel,
        "packageSha256": checksums[package_rel],
        "summarySha256": checksums["summary.json"],
    }
    return package_path, identity


def verify_release_download(download_dir: Path, package_mode: str) -> tuple[Path, str]:
    sums_path = download_dir / "SHA256SUMS"
    if not sums_path.is_file():
        raise ValueError("release download is missing SHA256SUMS")
    checksums = parse_sha256sums(sums_path)
    package_path = find_single_package(download_dir, package_mode)
    expected = checksums.get(package_path.name)
    if expected is None:
        raise ValueError(f"SHA256SUMS does not cover {package_path.name}")
    actual = sha256_file(package_path)
    if actual != expected:
        raise ValueError(
            f"SHA-256 mismatch for {package_path.name}: expected {expected}, got {actual}"
        )
    return package_path, actual


def format_status_summary(status: dict) -> tuple[str, str]:
    display = status.get("display")
    x11 = status.get("x11")
    lines: list[str] = []
    session = "unknown"
    if type(display) is dict:
        session = str(display.get("session", "unknown"))
        compositor = str(display.get("compositor", "unknown"))
        desktop = str(display.get("desktop", ""))
        override = str(display.get("override", "auto"))
        wl = display.get("wayland") if type(display.get("wayland")) is dict else {}
        bus = display.get("bus") if type(display.get("bus")) is dict else {}
        lines.append(
            f"display: session={session} compositor={compositor} desktop={desktop or '-'} "
            f"override={override} wayland={wl.get('connected', False)} bus={bus.get('connected', False)}"
        )
        providers = display.get("providers")
        if type(providers) is dict:
            for slot in PROVIDERS:
                row = providers.get(slot)
                if type(row) is dict:
                    reasons = row.get("reasons")
                    reason_text = (
                        ",".join(str(item) for item in reasons)
                        if type(reasons) is list and reasons
                        else "none"
                    )
                    lines.append(
                        f"  {slot:8s}: {row.get('name', '?')} [{row.get('state', '?')}] reasons={reason_text}"
                    )
    elif type(x11) is dict:
        session = "x11" if x11.get("connected") is True else "none"
        lines.append(f"display: legacy-x11 connected={x11.get('connected', False)}")
    else:
        lines.append("display: unavailable")

    if type(x11) is dict:
        lines.append(f"x11: connected={x11.get('connected', False)}")
    return session, "\n".join(lines)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)

    ci = sub.add_parser("verify-ci")
    ci.add_argument("--artifact-dir", type=Path, required=True)
    ci.add_argument("--package-mode", choices=("deb", "flatpak"), required=True)
    ci.add_argument("--run-id", required=True)
    ci.add_argument("--artifact-name", default="")
    ci.add_argument("--commit")
    ci.add_argument("--built-commit-parents", type=Path)
    ci.add_argument("--out-identity", type=Path)
    ci.add_argument("--print-field", choices=("package", "commit", "sha256"))

    rel = sub.add_parser("verify-release")
    rel.add_argument("--download-dir", type=Path, required=True)
    rel.add_argument("--package-mode", choices=("deb", "flatpak"), required=True)
    rel.add_argument("--print-field", choices=("package", "sha256"))

    st = sub.add_parser("status-summary")
    st.add_argument("--status-file", type=Path, required=True)
    st.add_argument("--require-session", choices=("wayland", "x11", "none"))

    try:
        args = parser.parse_args(argv)
        if args.command == "verify-ci":
            parents = (
                evidence.load_built_commit_parents(args.built_commit_parents)
                if args.built_commit_parents is not None
                else None
            )
            package_path, identity = verify_ci_artifact(
                args.artifact_dir,
                args.package_mode,
                args.run_id,
                artifact_name=args.artifact_name,
                commit=args.commit,
                built_parents=parents,
            )
            if args.out_identity is not None:
                evidence.write_output(
                    args.out_identity, json.dumps(identity, indent=2, ensure_ascii=False) + "\n"
                )
            if args.print_field == "package":
                print(package_path)
            elif args.print_field == "commit":
                print(identity["commitSha"])
            elif args.print_field == "sha256":
                print(identity["packageSha256"])
            else:
                print(json.dumps({"package": str(package_path), "identity": identity}, indent=2))
            return 0

        if args.command == "verify-release":
            package_path, digest = verify_release_download(args.download_dir, args.package_mode)
            if args.print_field == "package":
                print(package_path)
            elif args.print_field == "sha256":
                print(digest)
            else:
                print(json.dumps({"package": str(package_path), "sha256": digest}, indent=2))
            return 0

        status_obj = evidence.parse_report(args.status_file.read_text(encoding="utf-8"))
        session, text = format_status_summary(status_obj)
        print(text)
        if args.require_session is not None and session != args.require_session:
            print(
                f"error: expected display session {args.require_session!r}, got {session!r}",
                file=sys.stderr,
            )
            return 2
        return 0
    except (OSError, UnicodeError, ValueError, KeyError, TypeError, RecursionError) as error:
        print(f"error: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
