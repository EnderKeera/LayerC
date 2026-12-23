"""The Windows ZIP gate refuses any program set but the shipped one."""

import sys
import tempfile
import unittest
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import windows_package_check as gate  # noqa: E402

STEM = "LayerC-2.8.0-preview.1-windows-x64"


class WindowsPackageCheckTests(unittest.TestCase):
    def check(self, *, add=(), drop=(), empty=(), root=STEM):
        names = [name for name in (*gate.PROGRAMS, *gate.RUNTIME, *gate.NOTICES, "README.md", *add)
                 if name not in drop]
        with tempfile.TemporaryDirectory() as directory:
            package = Path(directory) / f"{STEM}.zip"
            with zipfile.ZipFile(package, "w") as archive:
                for name in names:
                    archive.writestr(f"{root}/{name}", b"" if name in empty else b"x")
            return gate.check(package)

    def test_accepts_the_shipped_programs(self):
        self.assertEqual(self.check(), [])

    def test_refuses_a_retired_editor_at_any_depth(self):
        for name in ("layere_win32.exe", "layere_fltk.exe", "old/layere_win32.EXE"):
            with self.subTest(name=name):
                failures = self.check(add=[name])
                self.assertEqual(len(failures), 1)
                self.assertIn(name, failures[0])

    def test_refuses_each_missing_program_or_runtime_file(self):
        for name in (*gate.PROGRAMS, *gate.RUNTIME):
            with self.subTest(name=name):
                self.assertEqual(len(self.check(drop=[name])), 1)

    def test_refuses_an_unexpected_library(self):
        self.assertIn("libstdc++-6.dll", self.check(add=["libstdc++-6.dll"])[0])

    def test_refuses_missing_notices_empty_files_and_a_foreign_root(self):
        self.assertIn("licenses/fltk/COPYING", self.check(drop=["licenses/fltk/COPYING"])[0])
        self.assertIn("layere.exe", self.check(empty=["layere.exe"])[0])
        self.assertIn("outside", self.check(root="LayerC-2.7.2-windows-x64")[0])


if __name__ == "__main__":
    unittest.main()
