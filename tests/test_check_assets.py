# SPDX-License-Identifier: MPL-2.0
"""An application's assets folder from its build to the car: the archive of an
untrusted build is refused before anything is unpacked (tools/check_assets.py),
and good files arrive unchanged through app-release.yml's own steps."""
import base64
import gzip
import os
from pathlib import Path
import re
import shutil
import stat
import unittest

import test_assets
from test_assets import END, ROOT, VERIFY, archive_of, elf, entry, run, ustar
from test_release_artifacts import WORKFLOW, run_script, step

CHECK = ROOT / "tools/check_assets.py"
MIB = 1 << 20
OK = entry("fonts/a.ttf", b"alpha")

REFUSED = {
    "symbolic link": (OK + entry("b", kind=b"2", link="/etc/passwd") + END, "not a regular file"),
    "link to a folder, then a file through it":
        (entry("d", kind=b"2", link="..") + entry("d/escaped", b"x") + END, "not a regular file"),
    "hard link": (OK + entry("b", kind=b"1", link="fonts/a.ttf") + END, "not a regular file"),
    "link name on a file": (OK + entry("b", b"beta", link="fonts/a.ttf") + END, "a link"),
    "character device": (OK + entry("b", kind=b"3") + END, "not a regular file"),
    "block device": (OK + entry("b", kind=b"4") + END, "not a regular file"),
    "fifo": (OK + entry("b", kind=b"6") + END, "not a regular file"),
    "sparse file": (OK + entry("b", b"beta", kind=b"S") + END, "not a regular file"),
    "pax header": (entry("pax", b"20 path=b/../../x\n", kind=b"x") + OK + END, "not a regular file"),
    "gnu long name": (entry("././@LongLink", b"x" * 120 + b"\0", kind=b"L") + OK + END, "not a regular file"),
    "gnu header": (OK + entry("b", b"beta", magic=b"ustar  \x00") + END, "not a ustar header"),
    "bad checksum": (OK + entry("b", b"beta", checksum=1) + END, "checksum"),
    "absolute path": (OK + entry("/tmp/b", b"beta") + END, "asset paths"),
    "absolute path in the prefix": (OK + entry("b", b"beta", prefix="/tmp") + END, "asset paths"),
    "..": (OK + entry("../escaped", b"beta") + END, "asset paths"),
    ".. inside": (OK + entry("./fonts/../../escaped", b"beta") + END, "asset paths"),
    ".. in the prefix": (OK + entry("escaped", b"beta", prefix="..") + END, "asset paths"),
    "folder ..": (OK + entry("../", kind=b"5") + END, "asset paths"),
    "duplicate": (OK + entry("./fonts/a.ttf", b"again") + END, "twice"),
    "duplicate folder": (OK + entry("d/", kind=b"5") + entry("d", kind=b"5") + END, "twice"),
    "folder over a file": (OK + entry("fonts/a.ttf/", kind=b"5") + END, "twice"),
    "file used as a folder": (OK + entry("fonts/a.ttf/b", b"beta") + END, "needs a folder"),
    "file over a folder": (OK + entry("fonts", b"beta") + END, "needs a folder"),
    "hidden file": (OK + entry(".hidden", b"beta") + END, "asset paths"),
    "space": (OK + entry("a b", b"beta") + END, "asset paths"),
    "workflow command": (OK + entry("a\n::error::b", b"beta") + END, "asset paths"),
    "not ASCII": (OK + entry("caf\u00e9", b"beta") + END, "asset paths"),
    "long name": (OK + entry("n" * 65, b"beta") + END, "asset paths"),
    "long path": (OK + entry("f" * 41, b"beta", prefix="d" * 60 + "/" + "e" * 59) + END, "asset paths"),
    "too deep": (OK + entry("a/b/c/d/e/f/g/h/i", b"beta") + END, "asset paths"),
    "bytes after a name": (OK + entry("b\0c", b"beta") + END, "invalid name"),
    "folder with data": (OK + entry("d/", b"x", kind=b"5") + END, "a folder with data"),
    "too many files": (b"".join(ustar(f"f{i}") for i in range(4097)) + END, "more than 4096"),
    "too many folders": (OK + b"".join(ustar(f"d{i}/", kind=b"5") for i in range(4096)) + END, "more than 4096"),
    "size above the archive's": (OK + ustar("b", size=1 << 32) + END, "cut short"),
    "compressed": (gzip.compress(entry("a", os.urandom(4096)) + END), "checksum|invalid number"),
    "no end": (OK, "cut short"),
    "one end block": (OK + bytes(512), "cut short"),
    "not whole blocks": (OK + END + bytes(7), "cut short"),
    "data after the end": (OK + END + entry("b", b"beta") + END, "after the archive's end"),
    "folders only": (entry("d/", kind=b"5") + END, "no files"),
    "empty archive": (END, "no files"),
    "nothing": (b"", "cut short"),
}


def files_in(folder):
    return {p.relative_to(folder).as_posix(): (p.read_bytes(), bool(p.stat().st_mode & 0o100))
            for p in folder.rglob("*") if p.is_file()}


class CheckAssetsTests(test_assets.KeyFixture):
    def check(self, path, name="out"):
        return run("python3", CHECK, path, "--extract", self.dir / "work" / name)

    def setUp(self):
        super().setUp()
        (self.dir / "work").mkdir()

    def refused(self, path, reason):
        before = {p for p in self.dir.rglob("*")}
        result = self.check(path)
        self.assertEqual(result.returncode, 1, result.stdout)
        self.assertRegex(result.stderr.decode(), rf"\A::error::assets: [^\n]*({reason})[^\n]*\n\Z")
        self.assertEqual({p for p in self.dir.rglob("*")}, before, "written before the check ended")

    def test_a_bad_archive_is_refused_before_anything_is_written(self):
        for label, (data, reason) in REFUSED.items():
            with self.subTest(label=label):
                path = self.dir / "assets.tar"
                path.write_bytes(data)
                self.refused(path, reason)

    def test_an_archive_above_the_limit_is_refused_unread(self):
        path = self.dir / "assets.tar"
        path.write_bytes(entry("a", b"alpha") + ustar("big", size=300 * MIB))
        os.truncate(path, 301 * MIB)
        self.refused(path, "exceed 256 MiB")

    def test_only_a_regular_file_is_read(self):
        good = self.dir / "good.tar"
        good.write_bytes(OK + END)
        link, pipe = self.dir / "link.tar", self.dir / "pipe.tar"
        link.symlink_to(good)
        os.mkfifo(pipe)
        self.refused(link, "symbolic links")
        self.refused(pipe, "not a regular file")

    def test_it_never_unpacks_over_a_folder_that_exists(self):
        path = self.dir / "assets.tar"
        path.write_bytes(OK + END)
        (self.dir / "work/out").mkdir()
        self.refused(path, "File exists")

    def test_a_good_archive(self):
        path = self.dir / "assets.tar"
        path.write_bytes(entry("./", kind=b"5") + entry("./fonts/", kind=b"5") + entry("./fonts/a.ttf", b"alpha" * 200) +
                         entry("f" * 40, b"far", prefix="d" * 60 + "/" + "e" * 58) +
                         entry("run.sh", b"#!", mode=0o6755) + entry("empty") + END)
        result = self.check(path)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout, b"assets: 4 files, 1005 bytes\n")
        out = self.dir / "work/out"
        self.assertEqual(files_in(out), {
            "fonts/a.ttf": (b"alpha" * 200, False), "run.sh": (b"#!", True), "empty": (b"", False),
            "d" * 60 + "/" + "e" * 58 + "/" + "f" * 40: (b"far", False)})
        self.assertEqual(stat.S_IMODE((out / "run.sh").stat().st_mode), 0o755)

    def test_as_many_files_as_the_packager_takes(self):
        path = self.dir / "assets.tar"
        path.write_bytes(b"".join(ustar(f"f{i}") for i in range(4096)) + END)
        self.assertEqual(self.check(path).returncode, 0)


def checked_out(job):
    """The manager files that `job` of the workflow checks out."""
    text = WORKFLOW.read_text(encoding="utf-8")
    section = re.search(rf"(?ms)^  {job}:\n.*?(?=^  [a-z]+:\n|\Z)", text).group(0)
    block = re.search(r"(?m)path: manager\n +persist-credentials: false\n +sparse-checkout: \|\n((?: {12}.*\n)+)", section)
    return block.group(1).split()


class WorkflowTests(test_assets.KeyFixture):
    """app-release.yml's steps, run as they stand with a throwaway key and only
    the files each job checks out."""

    FILES = {"fonts/Sans.ttf": bytes(range(256)) * 900, "fonts/OFL.txt": b"licence\n", "run.sh": b"#!/bin/sh\n"}

    def setUp(self):
        super().setUp()
        source = self.dir / "build-job/app"
        (source / "release").mkdir(parents=True)
        (source / "release/package.args").write_text("--app\ntest\n--compat\ndemo-1\n--name\nTest\n")
        for path, data in self.FILES.items():
            target = source / "assets" / path
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(data)
            target.chmod(0o755 if path.endswith(".sh") else 0o644)
        (source / "evo").write_bytes(elf(b"evo"))
        x86 = bytearray(elf(b"x86"))
        x86[18:20] = b"\x03\x00"
        (source / "x86").write_bytes(x86)
        self.source = source

    def bash(self, script, folder, **env):
        return run("bash", "--noprofile", "--norc", "-eo", "pipefail", "-c", script, cwd=folder,
                   env=dict(os.environ, **{k: str(v) for k, v in env.items()}))

    def build(self, prepare="true", assets="assets", prepare_x86=None):
        """Both build steps; prepare_x86 (None: no x86 build) changes the tree for the second."""
        result = self.bash(run_script("Build"), self.source, BUILD=prepare, PAYLOAD="evo", ASSETS=assets)
        if result.returncode == 0 and prepare_x86:
            result = self.bash(run_script("Build for the original NBT (x86)"), self.source,
                               BUILD=prepare_x86, PAYLOAD="x86", ASSETS=assets)
        return result

    def job(self, name):
        """A fresh runner for the job: its checkouts and the build's artifact."""
        folder = self.dir / f"{name}-job"
        for path in checked_out(name):
            (folder / "manager" / path).parent.mkdir(parents=True, exist_ok=True)
            source = ROOT / path
            (shutil.copytree if source.is_dir() else shutil.copy)(source, folder / "manager" / path)
        shutil.copytree(self.source / "release", folder / "app/release")
        shutil.copytree(self.source.parent / "out", folder / "unsigned")
        (folder / "temp").mkdir()
        return folder

    def check(self, x86=False, packed_max=None):
        folder = self.job("assets")
        if packed_max:  # a smaller limit than 64 MiB, for a smaller test
            packager = folder / "manager/tools/package.py"
            text = packager.read_text()
            self.assertIn("MAX_PAYLOAD = 64 * 1024 * 1024\n", text)
            packager.write_text(text.replace("MAX_PAYLOAD = 64 * 1024 * 1024\n", f"MAX_PAYLOAD = {packed_max}\n"))
        summary = folder / "summary.md"
        result = self.bash(run_script("Check the asset files and try the package"), folder,
                           GITHUB_STEP_SUMMARY=summary, APP="test", VERSION="1.2.3", SEQUENCE=1002003,
                           ASSETS="assets", PAYLOAD="evo", PAYLOAD_X86="x86" if x86 else "",
                           ARGS="app/release/package.args", ARGS_X86="app/release/package.args")
        return result, summary.read_text() if summary.exists() else ""

    def sign(self, x86=False):
        folder = self.job("sign")
        result = self.bash(run_script("Asset files"), folder, PAYLOAD_X86="x86" if x86 else "")
        if result.returncode:
            return result, folder
        action = folder / "manager/.github/actions/sign-package"
        script = "".join(line[8:] or "\n" for line in (action / "action.yml").read_text().split("      run: |\n", 1)[1]
                         .splitlines(keepends=True))
        shutil.copy(self.public, folder / "app/release/key.pem")
        for name, payload, assets, platform in (("evo", "unsigned/evo", "Sign", ""),
                                                ("x86", "unsigned/x86/x86", "Sign for the original NBT (x86)",
                                                 "qnx6.5-x86"))[:2 if x86 else 1]:
            given = re.search(r"assets: \$\{\{ inputs.assets != '' && '([a-z0-9-]+)' \|\| '' \}\}", step(assets)).group(1)
            result = self.bash(script, folder, GITHUB_ACTION_PATH=action, RUNNER_TEMP=folder / "temp",
                               GITHUB_OUTPUT=folder / "output",
                               SIGNING_KEY=base64.b64encode(self.key.read_bytes()).decode(),
                               PUBLIC_KEY="app/release/key.pem", ARGS="app/release/package.args", VERSION="1.2.3",
                               SEQUENCE=1002003, PAYLOAD=payload, ASSETS=given, PLATFORM=platform,
                               OUTPUT=f"signed/{name}.nbt")
            if result.returncode:
                break
        return result, folder

    def on_the_car(self, package):
        """What an update with this package installs, by the car's own code."""
        car = test_assets.AssetTransactionTests("command")
        car.key, car.public = self.key, self.public
        car.setUp()
        self.addCleanup(car.doCleanups)
        self.addCleanup(car.tearDown)
        car.private(car.state / "upload", package.read_bytes())
        result = car.command("begin")
        self.assertEqual(result.returncode, 0, result.stderr)
        return car.installed_assets()

    def test_the_files_arrive_unchanged_in_each_units_package(self):
        result = self.build("ln assets/fonts/Sans.ttf assets/same.ttf", prepare_x86="echo x86 >assets/fonts/unit.txt")
        self.assertEqual(result.returncode, 0, result.stderr)
        result, summary = self.check(x86=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("test 1.2.3, assets folder `assets` (NBT EVO)\n\n4 files, 450.0 KiB", summary)
        self.assertIn("test 1.2.3, assets folder `assets` (NBT, x86)\n\n5 files, 450.0 KiB", summary)
        self.assertIn("| `run.sh` (executable) |", summary)
        result, folder = self.sign(x86=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        evo = {**self.FILES, "same.ttf": self.FILES["fonts/Sans.ttf"], "nbt/name.txt": b"Test\n"}
        for name, expected, args in (("evo", evo, ()), ("x86", {**evo, "fonts/unit.txt": b"x86\n"},
                                                        ("--platform", "qnx6.5-x86"))):
            package = folder / f"signed/{name}.nbt"
            verified = run(VERIFY, *args, package, self.public, "test", "demo-1")
            self.assertEqual(verified.returncode, 0, verified.stderr)
            unpacked = self.dir / f"unpacked-{name}"
            (self.dir / "a.tar").write_bytes(archive_of(package.read_bytes()))
            self.assertEqual(run("python3", CHECK, self.dir / "a.tar", "--extract", unpacked).returncode, 0)
            self.assertEqual(files_in(unpacked), {p: (d, p.endswith(".sh")) for p, d in expected.items()})
        self.assertEqual(self.on_the_car(folder / "signed/evo.nbt"), evo)

    def test_without_assets_nothing_changes(self):
        self.assertEqual(self.build(assets="", prepare_x86="true").returncode, 0)
        out = self.source.parent / "out"
        self.assertEqual({p.relative_to(out).as_posix() for p in out.rglob("*") if p.is_file()}, {"evo", "x86/x86"})
        self.assertIn("        if: ${{ inputs.assets != '' }}\n", step("Asset files"))
        self.assertIn("\n  assets:\n    needs: build\n    if: ${{ inputs.assets != '' }}\n",
                      WORKFLOW.read_text(encoding="utf-8"))

    def test_a_bad_folder_fails_the_check_and_the_signing(self):
        for label, prepare in (("link", "ln -sf /etc/passwd assets/fonts/passwd"), ("fifo", "mkfifo assets/pipe"),
                               ("name", "touch 'assets/a b'"), ("hidden", "touch assets/.hidden"),
                               ("missing for x86", None)):
            with self.subTest(label=label):
                self.tearDown()
                self.setUp()
                if prepare is None:
                    self.assertNotEqual(self.build(prepare_x86="rm -r assets").returncode, 0)
                    continue
                self.assertEqual(self.build(prepare).returncode, 0)
                self.assertEqual(self.check()[0].returncode, 1)
                result, folder = self.sign()
                self.assertEqual(result.returncode, 1)
                self.assertFalse((folder / "assets").exists())
                self.assertFalse((folder / "signed").exists())

    def test_a_bad_x86_folder_fails_too(self):
        self.assertEqual(self.build(prepare_x86="ln -s /etc/passwd assets/passwd").returncode, 0)
        self.assertEqual(self.check(x86=True)[0].returncode, 1)
        self.assertEqual(self.sign(x86=True)[0].returncode, 1)

    def test_what_the_packager_refuses_fails_the_check(self):
        """A path of the icon and name, and more than fits once compressed."""
        for prepare, reason in (("mkdir assets/nbt; echo x >assets/nbt/name.txt", b"presentation path"),
                                ("head -c 1100000 /dev/urandom >assets/noise", b"assets exceed 64 MiB")):
            with self.subTest(prepare=prepare):
                self.tearDown()
                self.setUp()
                self.assertEqual(self.build(prepare).returncode, 0)
                result = self.check(packed_max=MIB)[0]
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(reason, result.stderr)

    def test_the_signing_job_unpacks_with_the_check_only(self):
        text = WORKFLOW.read_text(encoding="utf-8")
        code = "\n".join(line for line in text.splitlines() if not line.lstrip().startswith("#"))
        # The one tar program is the build job's, which writes the archive.
        sign = code[code.index("\n  sign:\n"):code.index("\n  verify:\n")]
        self.assertIsNone(re.search(r"(?<![\w.])tar ", code[code.index("\n  assets:\n    needs"):]))
        self.assertIn("ref: ${{ job.workflow_sha }}\n          path: manager\n", code)
        self.assertIn("tools/check_assets.py", checked_out("sign"))
        self.assertLess(sign.index("check_assets.py unsigned/assets.tar"), sign.index("secrets.APPS_SIGNING_KEY"))
        # Skipped without assets: a job that needs it would be skipped as well.
        self.assertIsNone(re.search(r"needs:.*\bassets\b", code))


if __name__ == "__main__":
    unittest.main()
