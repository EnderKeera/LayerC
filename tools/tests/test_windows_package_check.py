"""The Windows ZIP gate refuses any program set but the shipped one, and any
library the programs need that neither the package nor Windows provides."""

import contextlib
import io
import re
import struct
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import windows_package_check as gate  # noqa: E402

STEM = "LayerC-2.8.0-preview.1-windows-x64"
SECTION_RVA = 0x1000
SECTION_OFFSET = 0x200


def image(imports=(), delayed=(), *, machine=0x8664, magic=0x20B, attributes=1, directories=16):
    """A PE32+ file with one section that holds only its import tables."""
    normal_size = 20 * (len(imports) + 1) if imports else 0
    delayed_size = 32 * (len(delayed) + 1) if delayed else 0
    names = b""
    addresses = []
    for name in (*imports, *delayed):
        addresses.append(SECTION_RVA + normal_size + delayed_size + len(names))
        names += name.encode("latin-1") + b"\0"
    tables = b"".join(
        struct.pack("<5I", 1, 0, 0, address, 1) for address in addresses[: len(imports)]
    )
    tables = tables.ljust(normal_size, b"\0")
    tables += b"".join(
        struct.pack("<8I", attributes, address, 1, 1, 1, 0, 0, 0)
        for address in addresses[len(imports) :]
    )
    body = tables.ljust(normal_size + delayed_size, b"\0") + names

    directory = [(0, 0)] * directories
    if imports:
        directory[1] = (SECTION_RVA, normal_size)
    if delayed:
        directory[13] = (SECTION_RVA + normal_size, delayed_size)
    optional = struct.pack("<H106xI", magic, directories)
    optional += b"".join(struct.pack("<II", *entry) for entry in directory)
    header = b"MZ".ljust(0x3C, b"\0") + struct.pack("<I", 0x40) + b"PE\0\0"
    header += struct.pack("<HH12xHH", machine, 1, len(optional), 0x22) + optional
    header += b".rdata\0\0" + struct.pack(
        "<IIII16x", len(body), SECTION_RVA, len(body), SECTION_OFFSET
    )
    return header.ljust(SECTION_OFFSET, b"\0") + body


# Mixed case on purpose: the MSVC linker writes MSVCP140.dll, the file is msvcp140.dll.
CONTENTS = {
    **{
        name: image(("KERNEL32.dll", "MSVCP140.dll", "api-ms-win-crt-heap-l1-1-0.dll"))
        for name in gate.PROGRAMS
    },
    "msvcp140.dll": image(("VCRUNTIME140.dll", "VCRUNTIME140_1.dll")),
    "vcruntime140.dll": image(("KERNEL32.dll", "ucrtbase.dll")),
    "vcruntime140_1.dll": image(("VCRUNTIME140.dll",)),
}


class PackageCase(unittest.TestCase):
    @contextlib.contextmanager
    def package(self, *, add=None, drop=(), root=STEM):
        contents = {name: b"x" for name in (*gate.NOTICES, "README.md")} | CONTENTS | (add or {})
        with tempfile.TemporaryDirectory() as directory:
            package = Path(directory) / f"{STEM}.zip"
            with zipfile.ZipFile(package, "w") as archive:
                for name, data in contents.items():
                    if name not in drop:
                        archive.writestr(f"{root}/{name}", data)
            yield package

    def check(self, **changes):
        with self.package(**changes) as package:
            return gate.check(package)


class WindowsPackageCheckTests(PackageCase):
    def test_accepts_the_shipped_programs(self):
        self.assertEqual(self.check(), [])

    def test_refuses_a_retired_editor_at_any_depth(self):
        for name in ("layere_win32.exe", "layere_fltk.exe", "old/layere_win32.EXE"):
            with self.subTest(name=name):
                failures = self.check(add={name: CONTENTS["layere.exe"]})
                self.assertEqual(len(failures), 1)
                self.assertIn(name, failures[0])

    def test_refuses_each_missing_program_or_runtime_file(self):
        for name in gate.PROGRAMS:
            with self.subTest(name=name):
                self.assertEqual(len(self.check(drop=[name])), 1)
        for name in gate.RUNTIME:
            with self.subTest(name=name):
                self.assertIn(".dll files are", self.check(drop=[name])[0])

    def test_refuses_an_unexpected_library(self):
        failures = self.check(add={"libstdc++-6.dll": image(("KERNEL32.dll",))})
        self.assertIn("libstdc++-6.dll", failures[0])

    def test_refuses_missing_notices_empty_files_and_a_foreign_root(self):
        self.assertIn("licenses/fltk/COPYING", self.check(drop=["licenses/fltk/COPYING"])[0])
        self.assertEqual(self.check(add={"layere.exe": b""}), [f"empty files: {STEM}/layere.exe"])
        self.assertIn("outside", self.check(root="LayerC-2.7.2-windows-x64")[0])


class ImportCheckTests(PackageCase):
    def test_refuses_a_library_nobody_provides(self):
        for library in (
            "MSVCP140_1.dll",
            "CONCRT140.dll",
            "VCOMP140.dll",
            "ucrtbased.dll",
            "libstdc++-6.dll",
            "libwinpthread-1.dll",
        ):
            for kind in (
                {"imports": ("MSVCP140.dll", library)},
                {"imports": ("MSVCP140.dll",), "delayed": (library,)},
            ):
                with self.subTest(library=library, kind=kind):
                    self.assertEqual(
                        self.check(add={"layere.exe": image(**kind)}),
                        [
                            f"layere.exe needs {library.lower()}, "
                            "which is neither packaged nor part of Windows"
                        ],
                    )

    def test_checks_the_imports_of_packaged_libraries(self):
        failures = self.check(
            add={"msvcp140.dll": image(("VCRUNTIME140.dll", "VCRUNTIME140_1.dll", "missing.dll"))}
        )
        self.assertEqual(len(failures), 1)
        self.assertIn("msvcp140.dll needs missing.dll", failures[0])

    def test_a_library_in_a_subfolder_does_not_count(self):
        failures = self.check(
            add={"layere.exe": image(("MSVCP140.dll", "extra.dll")), "lib/extra.dll": image()}
        )
        self.assertIn("layere.exe needs extra.dll", failures[-1])

    def test_refuses_a_runtime_file_no_program_uses(self):
        self.assertEqual(
            self.check(add={"msvcp140.dll": image(("VCRUNTIME140.dll",))}),
            ["no packaged program uses vcruntime140_1.dll"],
        )
        # Libraries that only use each other are as unused as a single one.
        self.assertEqual(
            gate.import_failures({"a.exe": [], "b.dll": ["c.dll"], "c.dll": ["b.dll"]}),
            ["no packaged program uses b.dll", "no packaged program uses c.dll"],
        )

    def test_a_delayed_import_uses_a_packaged_library(self):
        self.assertEqual(
            self.check(add={"msvcp140.dll": image(("VCRUNTIME140.dll",), ("VCRUNTIME140_1.dll",))}),
            [],
        )

    def test_reports_an_unreadable_program(self):
        self.assertEqual(
            self.check(add={"layerd.exe": b"not a program"}),
            ["cannot read the imports of layerd.exe: not a Windows program"],
        )

    def test_reports_an_entry_the_archive_cannot_unpack(self):
        with self.package() as package:
            data = bytearray(package.read_bytes())
            at = data.index(CONTENTS["layerc.exe"])
            data[at + 4] ^= 0xFF
            package.write_bytes(data)
            failures = gate.check(package)
        self.assertEqual(len(failures), 1)
        self.assertIn("cannot read the imports of layerc.exe: Bad CRC-32", failures[0])

    def test_the_command_prints_the_imports_and_its_exit_code(self):
        for add, status in ({}, 0), ({"layerw.exe": image(("gone.dll",))}, 1):
            with self.subTest(status=status), self.package(add=add) as package:
                output, errors = io.StringIO(), io.StringIO()
                with (
                    mock.patch.object(sys, "argv", ["check", str(package)]),
                    contextlib.redirect_stdout(output),
                    contextlib.redirect_stderr(errors),
                ):
                    self.assertEqual(gate.main(), status)
                self.assertEqual(
                    "layerd.exe: api-ms-win-crt-heap-l1-1-0.dll, kernel32.dll, "
                    "msvcp140.dll" in output.getvalue(),
                    status == 0,
                )
                self.assertEqual("gone.dll" in errors.getvalue(), status == 1)


class ImageImportsTests(unittest.TestCase):
    def test_reads_normal_and_delayed_imports(self):
        self.assertEqual(
            gate.image_imports(image(("B.dll", "a.DLL"), ("c.dll", "b.dll"))),
            ["a.dll", "b.dll", "c.dll"],
        )
        self.assertEqual(gate.image_imports(image()), [])
        self.assertEqual(gate.image_imports(image(directories=0)), [])
        self.assertEqual(gate.image_imports(image(("a.dll",), directories=2)), ["a.dll"])

    def test_refuses_malformed_images(self):
        whole = image(("a.dll",))
        for reason, data in {
            "not a Windows program": b"",
            "truncated image": b"MZ",
            "no PE header": b"MZ".ljust(0x100, b"\0"),
            "not an x64 image": image(("a.dll",), machine=0x14C, magic=0x10B),
            "unreadable library name": image(("a b\x01.dll",)),
            "unterminated import table": image(("a.dll",) * (gate.MAX_IMPORTS + 1)),
            "unsupported delay-load table": image(delayed=("a.dll",), attributes=0),
            "is outside the file": whole.replace(
                struct.pack("<I", SECTION_RVA + 40), struct.pack("<I", 0x7000000)
            ),
        }.items():
            with self.subTest(reason=reason), self.assertRaisesRegex(gate.ImageError, reason):
                gate.image_imports(data)
        # A header too short for its directories must not read as "no imports".
        short = whole[:0x54] + b"\x10\0" + whole[0x56:]
        with self.assertRaisesRegex(gate.ImageError, "truncated image"):
            gate.image_imports(short)
        # The name at the very end of the file has lost its terminator.
        with self.assertRaisesRegex(gate.ImageError, "unreadable library name"):
            gate.image_imports(whole[:-1])

    def test_no_damage_escapes_as_another_error(self):
        whole = image(("a.dll", "b.dll"), ("c.dll",))
        damaged = [whole[:size] for size in range(len(whole))]
        for at in range(len(whole)):
            for value in (0x00, 0x7F, 0xFF):
                damaged.append(whole[:at] + bytes([value]) + whole[at + 1 :])
        for data in damaged:
            try:
                gate.image_imports(data)
            except gate.ImageError:
                pass


class RuntimeListTests(unittest.TestCase):
    """The build, the launcher and this gate name the same runtime files."""

    def names(self, path, pattern):
        match = re.search(pattern, (ROOT / path).read_text(encoding="utf-8"), re.DOTALL)
        self.assertIsNotNone(match, f"{path} no longer declares its runtime files")
        return sorted(re.findall(r"[\w+-]+\.dll", match[1]))

    def test_the_runtime_lists_agree(self):
        expected = sorted(gate.RUNTIME)
        self.assertEqual(
            self.names("CMakeLists.txt", r"set\(LAYERC_MSVC_RUNTIME_DLLS ([^)]*)\)"), expected
        )
        self.assertEqual(
            self.names("src/launcher/win32/install.hpp", r"launcher_runtime_files\{([^}]*)\}"),
            expected,
        )
        self.assertEqual(
            self.names(
                "src/gamebar/StageGameBarPackage.ps1", r"\$requiredDesktopRuntime = @\(([^)]*)\)"
            ),
            expected,
        )


if __name__ == "__main__":
    unittest.main()
