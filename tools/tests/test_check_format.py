"""The format gate covers LayerC's own sources and refuses unpinned formatters."""

import sys
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import check_format as subject  # noqa: E402


class CheckFormatTests(unittest.TestCase):
    def test_only_layerc_sources_are_selected(self):
        cpp, python = subject.split_sources(
            [
                "src/core/json.cpp",
                "src/core/include/layerc/core/json.hpp",
                "cmake/version.hpp.in",
                "third_party/miniz/miniz.c",
                "tools/check_format.py",
                "third_party/x.py",
                "README.md",
            ]
        )
        self.assertEqual(cpp, ["src/core/json.cpp", "src/core/include/layerc/core/json.hpp"])
        self.assertEqual(python, ["tools/check_format.py"])

    def test_both_formatters_are_pinned_with_hashes(self):
        text = subject.REQUIREMENTS.read_text(encoding="utf-8")
        for name in ("clang-format", "ruff"):
            self.assertRegex(subject.pinned_version(name, text), r"^\d+\.\d+\.\d+$")
        self.assertIn("--hash=sha256:", text)
        with self.assertRaises(subject.ToolError):
            subject.pinned_version("black", text)

    def test_another_version_is_refused(self):
        other = mock.Mock(stdout="clang-format version 1.2.3")
        with (
            mock.patch.object(subject.shutil, "which", return_value="clang-format"),
            mock.patch.object(subject.subprocess, "run", return_value=other),
            self.assertRaisesRegex(subject.ToolError, "found: clang-format version 1.2.3"),
        ):
            subject.find_tool("clang-format")

    def test_ci_runs_the_gate_with_the_pinned_tools(self):
        ci = (ROOT / ".github" / "workflows" / "ci.yml").read_text(encoding="utf-8")
        self.assertIn("--require-hashes -r tools/format-requirements.txt", ci)
        self.assertIn("tools/check_format.py", ci)


if __name__ == "__main__":
    unittest.main()
