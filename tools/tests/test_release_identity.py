import importlib.util
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).parents[2]
MODULE_PATH = ROOT / "tools" / "release_identity.py"
SPEC = importlib.util.spec_from_file_location("release_identity", MODULE_PATH)
assert SPEC and SPEC.loader
subject = importlib.util.module_from_spec(SPEC)
sys.modules[SPEC.name] = subject
SPEC.loader.exec_module(subject)

WORKFLOW = ROOT / ".github" / "workflows" / "release.yml"
BUILD_ACTION = ROOT / ".github" / "actions" / "build-package" / "action.yml"


def job_text(name: str) -> str:
    text = WORKFLOW.read_text(encoding="utf-8")
    match = re.search(
        rf"^  {re.escape(name)}:\n(.*?)(?=^  [a-z][a-z-]*:\n|\Z)",
        text,
        flags=re.MULTILINE | re.DOTALL,
    )
    assert match, f"release.yml has no {name} job"
    return match.group(1)


class ReleaseIdentityTests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.root = Path(self.directory.name)

    def tree(
        self,
        version="2.8.0",
        prerelease="",
        kind=None,
        title=None,
        entry_version=None,
        channel="rolling",
    ):
        name = f"{version}-{prerelease}" if prerelease else version
        kind = kind or ("development" if prerelease else "stable")
        (self.root / "CMakeLists.txt").write_text(
            f"project(LayerC VERSION {version} LANGUAGES C CXX)\n"
            f'set(LAYERC_PRERELEASE "{prerelease}")\n'
            f'set(LAYERC_UPDATE_CHANNEL "{channel}" CACHE STRING "tag")\n',
            encoding="utf-8",
        )
        for relative in subject._METAINFO:
            path = self.root / relative
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(
                "<component><releases>"
                f'<release version="{entry_version or version}" type="{kind}"/>'
                '<release version="2.7.2" type="stable"/>'
                "</releases></component>",
                encoding="utf-8",
            )
        (self.root / subject._NOTES).write_text(
            f"# LayerC {title or name}\n\nNotes.\n", encoding="utf-8"
        )

    def check(self, tag):
        return subject.check_release(self.root, tag, "rolling")

    def refuse(self, tag, message):
        with self.assertRaisesRegex(subject.ReleaseIdentityError, message):
            self.check(tag)

    def test_final_release_moves_the_feed(self):
        self.tree()
        self.assertEqual(
            self.check("v2.8.0").outputs(), "name=2.8.0\nprerelease=false\nsequence=2008000\n"
        )

    def test_preview_is_a_prerelease(self):
        self.tree(prerelease="preview.1")
        self.assertEqual(
            self.check("v2.8.0-preview.1").outputs(),
            "name=2.8.0-preview.1\nprerelease=true\nsequence=2008000\n",
        )

    def test_the_tag_must_be_the_declared_name(self):
        self.tree(prerelease="preview.2")
        for tag in (
            "v2.8.0",
            "v2.8.0-preview.1",
            "v2.8.0-preview.20",
            "2.8.0-preview.2",
            "v2.8.0-preview.2\n",
        ):
            with self.subTest(tag=tag):
                self.refuse(tag, "is not version 2.8.0-preview.2")

    def test_a_final_tree_refuses_a_preview_tag(self):
        self.tree()
        self.refuse("v2.8.0-preview.1", "is not version 2.8.0")

    def test_malformed_declarations(self):
        for prerelease in ("preview.0", "preview.01", "preview", "rc.1", " "):
            with self.subTest(prerelease=prerelease):
                self.tree(prerelease=prerelease)
                self.refuse(f"v2.8.0-{prerelease}", "is not empty or preview")
        for version in ("2.8", "2.08.0", "2.8.0.1"):
            with self.subTest(version=version):
                self.tree(version=version)
                self.refuse(f"v{version}", "is not major.minor.patch")
        for version in ("2.1000.0", "2.8.1000", "0.0.0"):
            with self.subTest(version=version):
                self.tree(version=version)
                self.refuse(f"v{version}", "does not map to an update sequence")

    def test_a_repeated_declaration_is_refused(self):
        self.tree()
        with (self.root / "CMakeLists.txt").open("a", encoding="utf-8") as stream:
            stream.write('set(LAYERC_PRERELEASE "preview.1")\n')
        self.refuse("v2.8.0", "LAYERC_PRERELEASE exactly once")

    def test_appstream_entry_and_type(self):
        self.tree(entry_version="2.7.9")
        self.refuse("v2.8.0", "needs one 2.8.0 release entry")
        self.tree(kind="development")
        self.refuse("v2.8.0", "must be type stable")
        self.tree(prerelease="preview.1", kind="stable")
        self.refuse("v2.8.0-preview.1", "must be type development")

    def test_release_notes_name_this_release(self):
        self.tree(title="2.8.0-preview.1")
        self.refuse("v2.8.0", "must start with")
        self.tree(prerelease="preview.1", title="2.8.0")
        self.refuse("v2.8.0-preview.1", "must start with")

    def test_channel(self):
        self.tree(channel="other")
        self.refuse("v2.8.0", "update channel is not rolling")

    def test_command_line(self):
        self.tree(prerelease="preview.1")
        output = self.root / "output"
        output.write_bytes(b"earlier=1\n")
        command = [
            sys.executable,
            str(MODULE_PATH),
            "--root",
            str(self.root),
            "--channel",
            "rolling",
            "--output",
            str(output),
            "--tag",
        ]
        refused = subprocess.run([*command, "v2.8.0"], capture_output=True, text=True)
        self.assertEqual(refused.returncode, 1)
        self.assertIn("::error::tag v2.8.0", refused.stdout)
        self.assertEqual(output.read_bytes(), b"earlier=1\n")
        passed = subprocess.run([*command, "v2.8.0-preview.1"], capture_output=True, text=True)
        self.assertEqual(passed.returncode, 0, passed.stdout + passed.stderr)
        self.assertEqual(
            output.read_bytes(),
            b"earlier=1\nname=2.8.0-preview.1\nprerelease=true\nsequence=2008000\n",
        )

    def test_this_tree_is_releasable(self):
        identity = subject.declared_identity(ROOT)
        self.assertEqual(subject.check_release(ROOT, f"v{identity.name}", "rolling"), identity)


class ReleaseWorkflowTests(unittest.TestCase):
    """A preview must not read the signing key or move the launcher feed."""

    def test_only_final_releases_sign_and_publish_the_feed(self):
        guard = "    if: needs.version.outputs.prerelease == 'false'\n"
        for name in ("sign-update", "publish-update"):
            with self.subTest(job=name):
                job = job_text(name)
                self.assertRegex(job, r"(?m)^    needs: \[version, ")
                self.assertIn(guard, job)

    def test_the_signing_key_and_feed_stay_in_the_guarded_jobs(self):
        text = WORKFLOW.read_text(encoding="utf-8")
        self.assertEqual(
            text.count("secrets.LAYERC_UPDATE_SIGNING_KEY"),
            job_text("sign-update").count("secrets.LAYERC_UPDATE_SIGNING_KEY"),
        )
        self.assertEqual(
            text.count("gh release upload"), job_text("publish-update").count("gh release upload")
        )

    def test_only_the_signing_job_uses_the_approval_environment(self):
        text = WORKFLOW.read_text(encoding="utf-8")
        self.assertEqual(text.count("environment: release-signing\n"), 1)
        self.assertIn("\n    environment: release-signing\n", job_text("sign-update"))

    def test_every_package_is_attested_before_the_release(self):
        publish = job_text("publish")
        attest = publish.index("uses: actions/attest-build-provenance@")
        self.assertIn("subject-checksums: release-input/SHA256SUMS", publish)
        self.assertLess(publish.index("> SHA256SUMS"), attest)
        self.assertLess(attest, publish.index("uses: softprops/action-gh-release@"))
        text = WORKFLOW.read_text(encoding="utf-8")
        for permission in ("id-token: write", "attestations: write"):
            self.assertEqual(text.count(permission), 1)
            self.assertIn(permission, publish)

    def test_disposable_key_signing_runs_before_any_tag(self):
        command = "python tests/update_release_tests.py"
        action = BUILD_ACTION.read_text(encoding="utf-8")
        self.assertEqual(action.count(command), 1)
        self.assertNotIn("secrets.", action)
        ci = (ROOT / ".github" / "workflows" / "ci.yml").read_text(encoding="utf-8")
        self.assertIn("uses: ./.github/actions/build-package", ci)
        sign = job_text("sign-update")
        self.assertLess(sign.index(command), sign.index("secrets.LAYERC_UPDATE_SIGNING_KEY"))

    def test_the_release_is_marked_from_the_checked_identity(self):
        self.assertIn("tools/release_identity.py", job_text("version"))
        self.assertIn(
            "prerelease: ${{ needs.version.outputs.prerelease == 'true' }}", job_text("publish")
        )
        self.assertIn(
            "make_latest: ${{ needs.version.outputs.prerelease == 'false' }}", job_text("publish")
        )


if __name__ == "__main__":
    unittest.main()
