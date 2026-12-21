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

    def meta(self, x86_args=None, payload_x86="build/x86/app.guest"):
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
                       PAYLOAD_X86=payload_x86, QNX="false", VERSION="", EXPECTED_APP="",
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


if __name__ == "__main__":
    unittest.main()
