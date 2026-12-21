# SPDX-License-Identifier: MPL-2.0
"""Check artifact routing for multiple calls to the app release workflow."""

from pathlib import Path
import os
import re
import subprocess
import tempfile
import unittest


WORKFLOW = Path(__file__).resolve().parents[1] / ".github/workflows/app-release.yml"


def artifact_names():
    text = WORKFLOW.read_text(encoding="utf-8")
    jobs = re.split(r"(?m)^  (build|sign|verify|publish):\s*$", text)
    result = {}
    for job, section in zip(jobs[1::2], jobs[2::2]):
        steps = re.findall(
            r"(?ms)^      - uses: actions/(upload|download)-artifact@[^\n]*\n"
            r"(?:(?!^      - |^  [a-z]+:).)*?^          name: ([^\n]+)",
            section,
        )
        for action, name in steps:
            key = job, action
            if key in result:
                raise ValueError(f"multiple artifact {action} steps in {job}")
            result[key] = name.strip()
    return result


def resolve(name, app):
    for expression in ("${{ steps.meta.outputs.app }}", "${{ needs.build.outputs.app }}"):
        name = name.replace(expression, app)
    if "${{" in name:
        raise ValueError(f"unrecognised expression: {name}")
    return name


class ReleaseArtifactTest(unittest.TestCase):
    def test_multiple_apps_keep_each_stage_separate(self):
        names = artifact_names()
        artifacts = {}
        for app in ("drive-view", "shift-view"):
            name = lambda job, action: resolve(names[job, action], app)
            unsigned = name("build", "upload")
            signed = name("sign", "upload")
            self.assertEqual(unsigned, name("sign", "download"))
            self.assertEqual(signed, name("verify", "download"))
            self.assertEqual(signed, name("publish", "download"))
            artifacts[app] = {unsigned, signed}
            self.assertEqual(len(artifacts[app]), 2)
        self.assertTrue(artifacts["drive-view"].isdisjoint(artifacts["shift-view"]))


def step(name):
    """A step of the workflow: its text, up to the next step."""
    text = WORKFLOW.read_text(encoding="utf-8")
    match = re.search(r"(?ms)^      - (?:name|uses): [^\n]*\n(?:(?!^      - ).)*", text[text.index(f"name: {name}\n") - 8:])
    return match.group(0)


def run_script(name):
    """The `run: |` block of step `name`, unindented."""
    lines = step(name).split("run: |\n", 1)[1].splitlines()
    return "\n".join(line[10:] for line in lines if line.startswith("          ") or not line.strip()) + "\n"


class PackageArgsX86Test(unittest.TestCase):
    """package-args-x86: the original NBT package's own description, optional."""

    def test_the_x86_package_is_signed_with_its_own_description_or_the_shared_one(self):
        self.assertRegex(WORKFLOW.read_text(encoding="utf-8"),
                         r"(?m)^      package-args-x86:\n(?:        .*\n)*?        default: \"\"$")
        evo, x86 = step("Sign"), step("Sign for the original NBT (x86)")
        self.assertIn("package-args: app/${{ inputs.package-args }}\n", evo)
        self.assertIn("package-args: app/${{ inputs.package-args-x86 || inputs.package-args }}\n", x86)

    def meta(self, x86_args=None, payload_x86="build/x86/app.guest", sdk_x86=""):
        with tempfile.TemporaryDirectory() as root:
            release = Path(root, "app/release")
            release.mkdir(parents=True)
            (release / "package.args").write_text("--app\naa\n--compat\naa-1\n")
            if x86_args is not None:
                (release / "package-x86.args").write_text(x86_args)
            output = Path(root, "output")
            env = dict(os.environ, GITHUB_OUTPUT=str(output), GITHUB_REF_NAME="v1.2.3",
                       ARGS="app/release/package.args",
                       ARGS_X86="app/release/package-x86.args" if x86_args is not None else "",
                       PAYLOAD="build/app.guest", BUILD_X86="make x86" if payload_x86 else "",
                       PAYLOAD_X86=payload_x86, SDK_X86=sdk_x86, QNX="false", VERSION="", EXPECTED_APP="",
                       NOTES_DIR="release/package.args", NOTES_NEEDED="false")
            done = subprocess.run(["bash", "-e", "-c", run_script("Version, sequence and package identity")],
                                  cwd=root, env=env, capture_output=True, text=True)
            return done.returncode, done.stdout + done.stderr

    def test_existing_callers_need_nothing_new(self):
        self.assertEqual(self.meta()[0], 0)
        self.assertEqual(self.meta(payload_x86="")[0], 0)

    def test_the_x86_description_declares_the_same_app_and_compat(self):
        self.assertEqual(self.meta("--app\naa\n--compat\naa-1\n--arg\nx86\n")[0], 0)
        code, out = self.meta("--app\naa\n--compat\naa-2\n")
        self.assertNotEqual(code, 0)
        self.assertIn("same --app and --compat", out)
        self.assertNotEqual(self.meta("--app\nbb\n--compat\naa-1\n")[0], 0)

    def test_the_x86_description_needs_an_x86_build(self):
        code, out = self.meta("--app\naa\n--compat\naa-1\n", payload_x86="")
        self.assertNotEqual(code, 0)
        self.assertIn("package-args-x86 goes with build-x86", out)


class SdkRefX86Test(unittest.TestCase):
    """sdk-ref-x86: the NBT package built against another SDK commit, after the NBT EVO build."""

    meta = PackageArgsX86Test.meta

    def test_another_sdk_for_the_x86_build(self):
        self.assertEqual(self.meta(sdk_x86="a" * 40)[0], 0)
        for sdk, payload in (("main", "build/x86/app.guest"), ("a" * 40, "")):
            with self.subTest(sdk=sdk, payload=payload):
                code, out = self.meta(payload_x86=payload, sdk_x86=sdk)
                self.assertNotEqual(code, 0)
                self.assertIn("sdk-ref-x86 is a commit", out)

    def test_it_replaces_the_sdk_only_after_the_nbt_evo_build(self):
        text = WORKFLOW.read_text(encoding="utf-8")
        build, swap, x86 = (text.index(f"name: {name}\n") for name in (
            "Build", "The NBT's SDK in place of the NBT EVO's", "Build for the original NBT (x86)"))
        self.assertLess(build, swap)
        self.assertLess(swap, x86)
        self.assertIn("make -C sdk toolchain", step("The NBT SDK's submodules and toolchain"))


class PrereleaseTest(unittest.TestCase):
    """Every release is a beta unless the caller says prerelease: false, whatever its version."""

    def test_the_input_defaults_to_a_pre_release(self):
        self.assertRegex(WORKFLOW.read_text(encoding="utf-8"),
                         r"(?m)^      prerelease:\n(?:        .*\n)*?        type: boolean\n        default: true$")
        self.assertIn("PRERELEASE: ${{ inputs.prerelease }}\n", step("Publish"))

    def publish(self, version, prerelease):
        with tempfile.TemporaryDirectory() as root:
            dist = Path(root, "dist")
            dist.mkdir()
            package = dist / f"aa-{version}.nbt"
            package.write_bytes(b"package")
            digest = subprocess.run(["sha256sum", str(package)], capture_output=True, text=True,
                                    check=True).stdout.split()[0]
            bin_dir = Path(root, "bin")
            bin_dir.mkdir()
            gh = bin_dir / "gh"
            gh.write_text('#!/bin/sh\nprintf \'%s\\n\' "$@" >"$GH_ARGS"\n')
            gh.chmod(0o755)
            args = Path(root, "gh-args")
            env = dict(os.environ, PATH=f"{bin_dir}:{os.environ['PATH']}", GH_ARGS=str(args),
                       APP="aa", COMPAT="aa-1", VERSION=version, SEQUENCE="1", VERIFIED=digest,
                       VERIFIED_X86="", MANAGER="NBTFoundry/manager@0", PUBLIC_KEY="", KEY_ID="",
                       TAG=f"v{version}", SOURCE="0" * 40, TARGET="--verify-tag",
                       NOTES="app/release/notes/missing.md", PRERELEASE=prerelease,
                       GITHUB_SERVER_URL="https://github.com", GITHUB_REPOSITORY="o/r", GITHUB_RUN_ID="1")
            subprocess.run(["bash", "-e", "-c", run_script("Publish")], cwd=root, env=env, check=True,
                           capture_output=True, text=True)
            return args.read_text().splitlines()

    def test_every_version_is_a_pre_release_by_default(self):
        for version in ("0.4.1", "1.0.0", "1.69.0"):
            self.assertIn("--prerelease", self.publish(version, "true"), version)

    def test_false_publishes_a_stable_release(self):
        for version in ("0.4.1", "1.4.0"):
            self.assertNotIn("--prerelease", self.publish(version, "false"), version)


if __name__ == "__main__":
    unittest.main()
