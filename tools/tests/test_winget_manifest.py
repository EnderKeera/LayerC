"""The winget manifests describe the release ZIP and only its two programs."""

import contextlib
import hashlib
import io
import re
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import winget_manifest as winget  # noqa: E402

STEM = "LayerC-2.8.0-windows-x64"
PROGRAMS = ("layerc.exe", "layerd.exe", "layere.exe", "layerw.exe")


class WingetManifestTests(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name)

    def archive(self, stem=STEM, folder=STEM, programs=PROGRAMS):
        path = self.root / f"{stem}.zip"
        with zipfile.ZipFile(path, "w") as package:
            for program in programs:
                package.writestr(f"{folder}/{program}", program)
        return path

    def test_installer_describes_the_archive(self):
        archive = self.archive()
        files = winget.manifests(archive, "2.8.0")
        self.assertEqual(
            {
                "EnderKeera.LayerC.yaml",
                "EnderKeera.LayerC.installer.yaml",
                "EnderKeera.LayerC.locale.en-US.yaml",
            },
            set(files),
        )
        installer = files["EnderKeera.LayerC.installer.yaml"]
        digest = hashlib.sha256(archive.read_bytes()).hexdigest().upper()
        self.assertIn(f"InstallerSha256: {digest}\n", installer)
        self.assertIn(f"/releases/download/v2.8.0/{STEM}.zip\n", installer)
        self.assertIn("ArchiveBinariesDependOnPath: true\n", installer)
        self.assertEqual(
            [f"{STEM}\\layerd.exe", f"{STEM}\\layere.exe"],
            re.findall(r"RelativeFilePath: (.+)", installer),
        )
        self.assertNotIn("layerc.exe", installer)
        for text in files.values():
            self.assertIn("PackageVersion: 2.8.0\n", text)

    def test_only_final_versions(self):
        archive = self.archive()
        for version in ("2.8.0-preview.3", "v2.8.0", "2.8", "02.8.0", "2.8.0\n"):
            with self.subTest(version), self.assertRaises(winget.ManifestError):
                winget.manifests(archive, version)

    def test_refuses_another_archive(self):
        cases = {
            "another version": {"stem": "LayerC-2.7.2-windows-x64"},
            "another folder": {"folder": "LayerC"},
            "a missing program": {"programs": PROGRAMS[:2]},
        }
        for name, contents in cases.items():
            archive = self.archive(**contents)
            with self.subTest(name), self.assertRaises(winget.ManifestError):
                winget.manifests(archive, "2.8.0")

    def test_output_must_be_empty(self):
        output = self.root / "out"
        arguments = [str(self.archive()), "--version", "2.8.0", "--output", str(output)]
        with (
            contextlib.redirect_stdout(io.StringIO()),
            contextlib.redirect_stderr(io.StringIO()),
        ):
            self.assertEqual(0, winget.main(arguments))
            self.assertEqual(3, len(list(output.iterdir())))
            self.assertEqual(1, winget.main(arguments))

    def test_release_job_keeps_the_token_to_final_tags_and_one_step(self):
        workflow = (ROOT / ".github/workflows/release.yml").read_text(encoding="utf-8")
        self.assertEqual(1, workflow.count("secrets.WINGET_TOKEN"))
        job = workflow[workflow.index("\n  winget:\n") :]
        self.assertIn("if: needs.version.outputs.prerelease == 'false'\n", job)
        self.assertIn("environment: winget-publish\n", job)
        self.assertRegex(job, r"KOMAC_SHA256: [0-9a-f]{64}\n")
        self.assertLess(job.index("sha256sum --check --strict\n"), job.index("WINGET_TOKEN"))


if __name__ == "__main__":
    unittest.main()
