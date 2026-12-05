# SPDX-License-Identifier: MPL-2.0
"""Check artifact routing for multiple calls to the app release workflow."""

from pathlib import Path
import re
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


if __name__ == "__main__":
    unittest.main()
