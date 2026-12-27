import hashlib
import importlib.util
import json
import os
import shutil
import stat
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

TOOLS_DIR = Path(__file__).parents[1]
MODULE_PATH = TOOLS_DIR / "linux_deploy.py"
SPEC = importlib.util.spec_from_file_location("linux_deploy", MODULE_PATH)
assert SPEC and SPEC.loader
subject = importlib.util.module_from_spec(SPEC)
sys.modules[SPEC.name] = subject
SPEC.loader.exec_module(subject)

COMMIT = "a" * 40
MERGE_COMMIT = "c" * 40
PARENT_BASE = "e" * 40


def _write_sha256sums(root: Path, files: list[str]) -> None:
    lines = []
    for rel in sorted(files):
        digest = hashlib.sha256((root / rel).read_bytes()).hexdigest()
        lines.append(f"{digest}  ./{rel}")
    (root / "SHA256SUMS").write_text("\n".join(lines) + "\n", encoding="utf-8")


class LinuxDeployTests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.root = Path(self.directory.name)

    def tearDown(self):
        self.directory.cleanup()

    def make_ci_artifact(
        self,
        package_mode: str = "flatpak",
        commit: str = COMMIT,
        clean: bool = True,
        overall: str = "pass",
        stage_status: str = "pass",
        name: str | None = None,
    ) -> Path:
        art = self.root / (name or f"ci-{package_mode}")
        (art / "packages").mkdir(parents=True)
        pkg_name = "LayerC.flatpak" if package_mode == "flatpak" else "layerc_2.7.2-1_amd64.deb"
        pkg_rel = f"packages/{pkg_name}"
        (art / pkg_rel).write_bytes(b"fake-package-bytes-" + package_mode.encode("ascii"))
        stage_key = "flatpak" if package_mode == "flatpak" else "package"
        summary = {
            "schemaVersion": 1,
            "commit": commit,
            "sourceTreeClean": clean,
            "automatedEvidence": {
                "overall": {"status": overall, "reason": ""},
                stage_key: {"status": stage_status, "reason": ""},
            },
        }
        (art / "summary.json").write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
        _write_sha256sums(art, ["summary.json", pkg_rel])
        return art

    def test_verify_ci_flatpak_and_deb_success_and_identity(self):
        for mode in ("flatpak", "deb"):
            with self.subTest(mode=mode):
                art = self.make_ci_artifact(mode)
                identity_out = self.root / f"identity-{mode}.json"
                proc = subprocess.run(
                    [
                        sys.executable,
                        str(MODULE_PATH),
                        "verify-ci",
                        "--artifact-dir",
                        str(art),
                        "--package-mode",
                        mode,
                        "--run-id",
                        "424242",
                        "--commit",
                        COMMIT,
                        "--out-identity",
                        str(identity_out),
                        "--print-field",
                        "package",
                    ],
                    capture_output=True,
                    text=True,
                    encoding="utf-8",
                )
                self.assertEqual(0, proc.returncode, proc.stderr)
                pkg_path = Path(proc.stdout.strip())
                self.assertTrue(pkg_path.is_file())
                identity = json.loads(identity_out.read_text(encoding="utf-8"))
                self.assertEqual("ci-artifact", identity["source"])
                self.assertEqual("424242", identity["runId"])
                self.assertEqual(COMMIT, identity["commitSha"])
                self.assertEqual(mode, identity["packageMode"])
                self.assertEqual(
                    hashlib.sha256(pkg_path.read_bytes()).hexdigest(),
                    identity["packageSha256"],
                )

    def test_verify_ci_accepts_pr_merge_commit_only_with_valid_parents(self):
        art = self.make_ci_artifact("flatpak", commit=MERGE_COMMIT)
        with self.assertRaisesRegex(ValueError, "verified PR merge commit"):
            subject.verify_ci_artifact(art, "flatpak", "100", commit=COMMIT)
        with self.assertRaisesRegex(ValueError, "verified PR merge commit"):
            subject.verify_ci_artifact(
                art, "flatpak", "100", commit=COMMIT, built_parents=[COMMIT, PARENT_BASE]
            )
        pkg, identity = subject.verify_ci_artifact(
            art, "flatpak", "100", commit=COMMIT, built_parents=[PARENT_BASE, COMMIT]
        )
        self.assertEqual("LayerC.flatpak", pkg.name)
        self.assertEqual(MERGE_COMMIT, identity["commitSha"])

    def test_verify_ci_rejects_tampering_dirty_tree_and_failed_stages(self):
        art = self.make_ci_artifact("flatpak")
        (art / "packages/LayerC.flatpak").write_bytes(b"tampered")
        with self.assertRaisesRegex(ValueError, "SHA-256 mismatch"):
            subject.verify_ci_artifact(art, "flatpak", "100")

        dirty = self.make_ci_artifact("deb", clean=False, name="ci-deb-dirty")
        with self.assertRaisesRegex(ValueError, "sourceTreeClean"):
            subject.verify_ci_artifact(dirty, "deb", "100")

        failed_stage = self.make_ci_artifact(
            "deb", stage_status="unavailable", name="ci-deb-failed"
        )
        with self.assertRaisesRegex(ValueError, "stage 'package' did not pass"):
            subject.verify_ci_artifact(failed_stage, "deb", "100")

        unsafe = self.root / "unsafe-sums"
        unsafe.mkdir()
        (unsafe / "SHA256SUMS").write_text("0" * 64 + "  ../escape\n", encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "unsafe path"):
            subject.parse_sha256sums(unsafe / "SHA256SUMS")

    def test_verify_release_download(self):
        dl = self.root / "release"
        dl.mkdir()
        pkg = dl / "layerc-2.7.2-x86_64.flatpak"
        pkg.write_bytes(b"release-flatpak")
        digest = hashlib.sha256(pkg.read_bytes()).hexdigest()
        (dl / "SHA256SUMS").write_text(f"{digest}  {pkg.name}\n", encoding="utf-8")
        found, actual = subject.verify_release_download(dl, "flatpak")
        self.assertEqual(pkg, found)
        self.assertEqual(digest, actual)

        pkg.write_bytes(b"corrupted")
        with self.assertRaisesRegex(ValueError, "SHA-256 mismatch"):
            subject.verify_release_download(dl, "flatpak")

    def test_status_summary_and_session_assertion(self):
        status_file = self.root / "status.json"
        status_file.write_text(
            json.dumps(
                {
                    "display": {
                        "session": "wayland",
                        "override": "wayland",
                        "desktop": "KDE",
                        "compositor": "kwin",
                        "wayland": {"connected": True},
                        "bus": {"connected": True},
                        "providers": {
                            "windows": {"name": "kwin_dbus", "state": "active", "reasons": []},
                            "input": {
                                "name": "x11_xi2",
                                "state": "degraded",
                                "reasons": ["xwayland_focus_only", "evdev_not_enabled"],
                            },
                        },
                    },
                    "x11": {"connected": True},
                }
            ),
            encoding="utf-8",
        )
        ok = subprocess.run(
            [
                sys.executable,
                str(MODULE_PATH),
                "status-summary",
                "--status-file",
                str(status_file),
                "--require-session",
                "wayland",
            ],
            capture_output=True,
            text=True,
            encoding="utf-8",
        )
        self.assertEqual(0, ok.returncode, ok.stderr)
        self.assertIn("compositor=kwin", ok.stdout)
        self.assertIn("xwayland_focus_only,evdev_not_enabled", ok.stdout)

        mismatch = subprocess.run(
            [
                sys.executable,
                str(MODULE_PATH),
                "status-summary",
                "--status-file",
                str(status_file),
                "--require-session",
                "none",
            ],
            capture_output=True,
            text=True,
            encoding="utf-8",
        )
        self.assertEqual(2, mismatch.returncode)


def _find_bash() -> str | None:
    candidates: list[str] = []
    if os.name == "nt":
        candidates.extend(
            [
                r"C:\Program Files\Git\bin\bash.exe",
                r"C:\Program Files\Git\usr\bin\bash.exe",
                r"C:\Program Files (x86)\Git\bin\bash.exe",
            ]
        )
        git = shutil.which("git")
        if git:
            git_root = Path(git).resolve().parents[1]
            candidates.extend([str(git_root / "bin/bash.exe"), str(git_root / "usr/bin/bash.exe")])
    which_bash = shutil.which("bash")
    if which_bash and not (os.name == "nt" and which_bash.lower().endswith(r"\system32\bash.exe")):
        candidates.append(which_bash)
    for candidate in candidates:
        if not Path(candidate).is_file():
            continue
        try:
            probe = subprocess.run(
                [candidate, "-c", "true"],
                capture_output=True,
                timeout=5,
            )
            if probe.returncode == 0:
                return candidate
        except OSError:
            continue
    return None


class LinuxShellHarnessTests(unittest.TestCase):
    def setUp(self):
        self.bash = _find_bash()
        if self.bash is None:
            self.skipTest("bash is not installed")
        self.directory = tempfile.TemporaryDirectory()
        self.root = Path(self.directory.name)

    def tearDown(self):
        self.directory.cleanup()

    def _to_bash_path(self, path: Path) -> str:
        proc = subprocess.run(
            [self.bash, "-c", 'cygpath -u "$1" 2>/dev/null || printf "%s" "$1"', "_", str(path)],
            capture_output=True,
            text=True,
            encoding="utf-8",
            check=True,
        )
        return proc.stdout.strip()

    def _make_fake_binaries(self, session_name: str) -> tuple[Path, Path]:
        fake_bin = self.root / "fake-bin"
        state_dir = self.root / "fake-state"
        fake_bin.mkdir()
        state_dir.mkdir()
        state_posix = self._to_bash_path(state_dir)
        status_json = json.dumps(
            {
                "display": {
                    "session": session_name,
                    "override": "auto",
                    "desktop": "KDE" if session_name == "wayland" else "",
                    "compositor": "kwin" if session_name == "wayland" else "none",
                    "wayland": {"connected": session_name == "wayland"},
                    "bus": {"connected": session_name == "wayland"},
                    "providers": {
                        "windows": {"name": "kwin_dbus", "state": "active", "reasons": []},
                    },
                },
                "x11": {"connected": False},
            }
        )
        layerd = fake_bin / "layerd"
        layerd.write_text(
            "#!/usr/bin/env bash\n"
            f'state="{state_posix}"\n'
            'rm -f "$state/stop"\n'
            ': >"$state/ready"\n'
            'while [[ ! -f "$state/stop" ]]; do sleep 0.05; done\n'
            'rm -f "$state/ready"\n',
            encoding="utf-8",
            newline="\n",
        )
        layerctl = fake_bin / "layerctl"
        layerctl.write_text(
            "#!/usr/bin/env bash\n"
            f'state="{state_posix}"\n'
            'case "${1:-}" in\n'
            '  status) [[ -f "$state/ready" ]] || exit 1\n'
            f"    printf '%s\\n' '{status_json}' ;;\n"
            '  stop) : >"$state/stop" ;;\n'
            "  *) exit 2 ;;\n"
            "esac\n",
            encoding="utf-8",
            newline="\n",
        )
        for exe in (layerd, layerctl):
            exe.chmod(exe.stat().st_mode | stat.S_IXUSR | stat.S_IXGRP | stat.S_IXOTH)
        return fake_bin, state_dir

    def test_shell_scripts_have_valid_syntax(self):
        for name in (
            "deploy-linux-test.sh",
            "run-linux-wayland-evidence.sh",
            "submit-desktop-evidence.sh",
            "run-linux-v26-evidence.sh",
        ):
            script = TOOLS_DIR / name
            if os.name != "nt":
                self.assertNotIn(b"\r\n", script.read_bytes(), f"{name} must use LF line endings")
            proc = subprocess.run(
                [self.bash, "-n", self._to_bash_path(script)],
                capture_output=True,
                text=True,
                encoding="utf-8",
            )
            self.assertEqual(0, proc.returncode, proc.stderr)

    def test_wayland_evidence_refuses_non_wayland_and_completes_ci_mock_run(self):
        script = self._to_bash_path(TOOLS_DIR / "run-linux-wayland-evidence.sh")
        env = dict(os.environ)
        env["PYTHON"] = sys.executable
        env["XDG_SESSION_TYPE"] = "x11"
        env.pop("WAYLAND_DISPLAY", None)
        refused = subprocess.run(
            [self.bash, script, "kde", "native"],
            capture_output=True,
            text=True,
            encoding="utf-8",
            env=env,
        )
        self.assertEqual(77, refused.returncode, refused.stderr)

        fake_bin, _ = self._make_fake_binaries("wayland")
        identity = self.root / "layerc-linux-build-identity.json"
        identity.write_text(
            json.dumps(
                {
                    "schemaVersion": 1,
                    "source": "ci-artifact",
                    "runId": "555123",
                    "commitSha": COMMIT,
                    "artifactName": "layerc-linux-debian-stable-evidence",
                    "packageMode": "deb",
                    "packageFile": "packages/layerc_2.7.2-1_amd64.deb",
                    "packageSha256": "4" * 64,
                    "summarySha256": "5" * 64,
                }
            )
            + "\n",
            encoding="utf-8",
            newline="\n",
        )
        ev_root = self.root / "ev-out"
        env.update(
            XDG_SESSION_TYPE="wayland",
            WAYLAND_DISPLAY="wayland-0",
            XDG_CURRENT_DESKTOP="KDE",
            LAYERC_BIN_DIR=self._to_bash_path(fake_bin),
            LAYERC_EVIDENCE_DIR=self._to_bash_path(ev_root),
            LAYERC_BUILD_IDENTITY=self._to_bash_path(identity),
            LAYERC_MANUAL_RESULT="pass",
            LAYERC_MANUAL_NOTES="mock physical run",
            LAYERC_RESOURCE_SAMPLES="0",
        )
        proc = subprocess.run(
            [self.bash, script, "kde", "native"],
            capture_output=True,
            text=True,
            encoding="utf-8",
            env=env,
        )
        self.assertEqual(0, proc.returncode, proc.stdout + "\n" + proc.stderr)
        runs = list(ev_root.glob("*-kde-native"))
        self.assertEqual(1, len(runs))
        run_dir = runs[0]
        for expected in (
            "summary.json",
            "SHA256SUMS",
            "status-before.json",
            "status-after.json",
            "environment.txt",
            "compositor-versions.txt",
            "manual-result.txt",
            "layerc-linux-build-identity.json",
        ):
            self.assertTrue((run_dir / expected).is_file(), f"missing {expected}")

        # Verify desktop_evidence_layerc.py turns the harness output into a valid report.
        report_out = self.root / "wayland-report.json"
        adapter = subprocess.run(
            [
                sys.executable,
                str(TOOLS_DIR / "desktop_evidence_layerc.py"),
                "linux-report",
                "--evidence",
                str(run_dir),
                "--desktop",
                "kde",
                "--package-mode",
                "native",
                "--session-type",
                "wayland",
                "--identity",
                str(run_dir / "layerc-linux-build-identity.json"),
                "--commit",
                COMMIT,
                "--repository",
                "EnderKeera/LayerC",
                "--os",
                "Debian GNU/Linux 13",
                "--machine",
                "physical",
                "--out",
                str(report_out),
            ],
            capture_output=True,
            text=True,
            encoding="utf-8",
        )
        self.assertEqual(0, adapter.returncode, adapter.stderr)
        report = json.loads(report_out.read_text(encoding="utf-8"))
        self.assertEqual("layerc-linux-wayland-native", report["harness"]["id"])
        self.assertEqual("kde-wayland", report["environment"]["session"])
        self.assertEqual("ci-artifact", report["build"]["source"])

    def test_deploy_script_refuses_deb_sudo_without_opt_in_and_runs_headless_smoke(self):
        script = self._to_bash_path(TOOLS_DIR / "deploy-linux-test.sh")
        fake_deb = self.root / "layerc_2.7.2-1_amd64.deb"
        fake_deb.write_bytes(b"fake-deb")
        stage = self.root / "stage"
        env = dict(os.environ)
        env["PYTHON"] = sys.executable

        refused = subprocess.run(
            [
                self.bash,
                script,
                "deploy",
                "--from-package",
                self._to_bash_path(fake_deb),
                "--mode",
                "deb",
                "--stage-dir",
                self._to_bash_path(stage),
            ],
            capture_output=True,
            text=True,
            encoding="utf-8",
            env=env,
        )
        self.assertNotEqual(0, refused.returncode)
        self.assertIn("--install-deb", refused.stderr)

        dl_only = subprocess.run(
            [
                self.bash,
                script,
                "deploy",
                "--from-package",
                self._to_bash_path(fake_deb),
                "--mode",
                "deb",
                "--stage-dir",
                self._to_bash_path(stage),
                "--download-only",
            ],
            capture_output=True,
            text=True,
            encoding="utf-8",
            env=env,
        )
        self.assertEqual(0, dl_only.returncode, dl_only.stderr)

        fake_bin, _ = self._make_fake_binaries("none")
        smoke = subprocess.run(
            [
                self.bash,
                script,
                "smoke",
                "--mode",
                "native",
                "--session",
                "headless",
                "--bin-dir",
                self._to_bash_path(fake_bin),
            ],
            capture_output=True,
            text=True,
            encoding="utf-8",
            env=env,
        )
        self.assertEqual(0, smoke.returncode, smoke.stdout + "\n" + smoke.stderr)
        self.assertIn("Smoke passed (native, headless).", smoke.stdout)


if __name__ == "__main__":
    unittest.main()
