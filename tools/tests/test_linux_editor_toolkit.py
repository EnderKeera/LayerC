"""Compile/link policy: changing a toolkit in place must invalidate a pass."""

import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path


@unittest.skipUnless(
    sys.platform.startswith("linux") and shutil.which("cmake"), "Linux editor CMake probe"
)
class LinuxEditorToolkitTest(unittest.TestCase):
    def test_header_and_link_must_agree_on_each_configure(self):
        helper = Path(__file__).resolve().parents[2] / "cmake/LinuxEditorToolkit.cmake"
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            headers = root / "usr/include/FL"
            headers.mkdir(parents=True)
            (root / "CMakeLists.txt").write_text(f'''cmake_minimum_required(VERSION 3.28)
project(toolkit_probe LANGUAGES CXX)
include("{helper.as_posix()}")
set(LAYERC_EDITOR_SYSROOT "${{CMAKE_CURRENT_SOURCE_DIR}}")
set(LAYERC_FLTK_VERSION 1.4.5)
if(TEST_PROVIDER)
    set(LAYERC_HAVE_SDBUS ON)
    set(LAYERC_FLTK_FALLBACK OFF)
    set(LAYERC_REQUIRE_EDITOR ON)
    include("{helper.with_name("LinuxEditorGUI.cmake").as_posix()}")
endif()
layerc_system_fltk_capabilities()
file(WRITE "${{CMAKE_BINARY_DIR}}/flags" "${{layerc_fltk_x11}}:${{layerc_fltk_wayland}}")
if(layerc_fltk_problem)
    message(FATAL_ERROR "${{layerc_fltk_problem}}")
endif()
''')
            config = headers / "fl_config.h"
            config.write_text("#define FLTK_USE_X11 1\n#define FLTK_USE_WAYLAND 1\n")
            platform = headers / "platform.H"
            x11 = "inline void *fl_x11_display() { return nullptr; }\ninline int XFlush(void*) { return 0; }\n"
            wayland = (
                "inline void *fl_wl_display() { return nullptr; }\n"
                "inline void *fl_wl_xid(const void*) { return nullptr; }\n"
            )
            platform.write_text(x11 + wayland)

            def configure(accepted, *, only=False, provider=False, flags=None):
                args = [
                    "cmake",
                    "-S",
                    root,
                    "-B",
                    root / "build",
                    f"-DLAYERC_EDITOR_X11_ONLY={int(only)}",
                    f"-DTEST_PROVIDER={int(provider)}",
                ]
                # The Linux builder installs Ninja, not necessarily Make.
                if shutil.which("ninja"):
                    args.extend(["-G", "Ninja"])
                if provider:
                    config_tool = root / "fltk-config"
                    config_tool.write_text('#!/bin/sh\ncase "$1" in --version) echo 1.4.5;; esac\n')
                    config_tool.chmod(0o700)
                    args.append(f"-DLAYERC_FLTK_CONFIG={config_tool}")
                result = subprocess.run(args, capture_output=True, text=True)
                self.assertEqual(result.returncode == 0, accepted, result.stdout + result.stderr)
                if not accepted:
                    self.assertIn(
                        "X11 backend" if only else "LAYERC_EDITOR_X11_ONLY",
                        " ".join(result.stderr.split()),
                    )
                if flags is not None:
                    self.assertEqual((root / "build/flags").read_text(), flags)

            configure(True)
            # Symbols alone aren't enough if the toolkit reports no backend.
            config.write_text("#define FLTK_USE_X11 1\n")
            configure(False)
            # Nor are matching headers with a library missing the Wayland symbol.
            config.write_text("#define FLTK_USE_X11 1\n#define FLTK_USE_WAYLAND 1\n")
            for symbol in ("fl_wl_display() {", "fl_wl_xid(const void*) {"):
                broken = "\n".join(
                    line.split(" {")[0].removeprefix("inline ") + ";" if symbol in line else line
                    for line in wayland.splitlines()
                )
                platform.write_text(x11 + broken + "\n")
                configure(False)
            configure(True, only=True, flags="1:0")
            config.write_text("#define FLTK_USE_X11 1\n")
            platform.write_text(x11)
            configure(True, only=True, flags="1:0")
            config.write_text("#define FLTK_USE_X11 0\n")
            configure(False, only=True, flags="0:0")
            config.write_text("#define FLTK_USE_X11 1\n")
            platform.write_text("void *fl_x11_display();\ninline int XFlush(void*) { return 0; }\n")
            configure(False, only=True, flags="0:0")
            configure(False, only=True, provider=True)

            # A Wayland symbol alone does not prove the hybrid link. Even
            # the Wayland probe must retain the editor's X11 dependency.
            config.write_text("#define FLTK_USE_X11 1\n#define FLTK_USE_WAYLAND 1\n")
            platform.write_text(
                "inline void *fl_x11_display() { return nullptr; }\nint XFlush(void*);\n" + wayland
            )
            configure(False, only=True, flags="0:0")


if __name__ == "__main__":
    unittest.main()
