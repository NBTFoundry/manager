#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""A fix's test fails without the fix: ci.yml, on each push to main; before pushing:

    python3 tools/fix_proof.py origin/main HEAD

Each commit of <before>..<after> that changes src/, plugin/ or apps/ and tests: its new and changed
tests run on the code before it, and one of them at least must fail. The three tests of a slow-disk
fix once passed without it, and nobody saw (5183a74). A commit whose tests cannot show it says why in
its message:

    No-proof: the calls it bounds cannot be made slow here

Needs the SDK beside this checkout (../sdk) and the zstd submodule, as `make test` does.
"""
import argparse
import ast
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
CODE = ("src/", "plugin/", "apps/")
OLD = CODE + ("include/",)


def git(*args, cwd=ROOT, check=True):
    done = subprocess.run(["git", *args], cwd=cwd, capture_output=True, check=False)
    if check and done.returncode:
        sys.exit(f"fix_proof: git {' '.join(args)}: {done.stderr.decode().strip()}")
    return done.stdout if done.returncode == 0 else None


def python_tests(text):
    """{Class.test: its source} of a test file."""
    lines, found = text.split("\n"), {}
    for node in ast.parse(text).body:
        for item in node.body if isinstance(node, ast.ClassDef) else []:
            if isinstance(item, ast.FunctionDef) and item.name.startswith("test"):
                found[f"{node.name}.{item.name}"] = "\n".join(lines[item.lineno - 1:item.end_lineno])
    return found


def binary_of(makefile, source):
    """The Makefile's program of a C++ test file, or None."""
    found = re.search(r"^\$\(BUILD_DIR\)/([\w-]+):[^\n]*/" + re.escape(Path(source).stem) + r"\.o\b", makefile, re.M)
    return found[1] if found else None


def changed_tests(commit, makefile):
    """(Python test ids, C++ test programs) that `commit` adds or changes."""
    ids, programs = [], []
    for name in git("diff-tree", "--no-commit-id", "--name-only", "-r", commit).decode().split("\n"):
        new = git("show", f"{commit}:{name}", check=False) if name.startswith("tests/") else None
        if new is None:
            continue
        if re.fullmatch(r"tests/test_\w+\.py", name):
            before = python_tests((git("show", f"{commit}^:{name}", check=False) or b"").decode())
            ids += [f"{Path(name).stem}.{test}" for test, text in python_tests(new.decode()).items()
                    if before.get(test) != text]
        elif re.fullmatch(r"tests/test_\w+\.cpp", name):
            program = binary_of(makefile, name)
            programs += [program] if program else []
    return ids, programs


def verdict(results):
    """One line for a commit's results {test: failed}, and whether it is proven."""
    failed = [name for name, fails in results.items() if fails]
    if failed:
        passed = [name for name in results if name not in failed]
        return True, f"{len(failed)} of {len(results)} tests fail without it: {', '.join(failed)}" + (
            f"; these pass: {', '.join(passed)}" if passed else "")
    return False, f"all {len(results)} of its tests pass without it" if results else "no test of its own to run"


def old_code(commit, tree):
    """`tree`, a checkout of `commit`, with the code of the commit before."""
    for name in git("diff-tree", "--no-commit-id", "--name-only", "-r", commit).decode().split("\n"):
        if name.startswith(OLD):
            before = git("show", f"{commit}^:{name}", check=False)
            if before is None:
                (tree / name).unlink(missing_ok=True)
            else:
                (tree / name).parent.mkdir(parents=True, exist_ok=True)
                (tree / name).write_bytes(before)


def run(tree, ids, programs, jobs):
    """{test: failed} on `tree`'s code; a C++ test that does not build there fails."""
    build = tree / "build"
    env = dict(os.environ, NBT_BUILD_DIR=str(build))
    made = subprocess.run(["make", "-k", f"-j{jobs}", f"BUILD_DIR={build}", "host"], cwd=tree, env=env,
                          capture_output=True, text=True, errors="replace", check=False)
    if ids and not (build / "manager-gui-host").exists():
        sys.exit("fix_proof: the code before does not build:\n" + made.stderr[-3000:])

    def fails(command, cwd):
        try:
            return subprocess.run(command, cwd=cwd, env=env, capture_output=True, timeout=180,
                                  check=False).returncode != 0
        except (OSError, subprocess.TimeoutExpired):
            return True
    results = {name: fails([build / name], tree) for name in programs}
    with ThreadPoolExecutor(jobs) as pool:
        results.update(zip(ids, pool.map(
            lambda test: fails([sys.executable, "-m", "unittest", test], tree / "tests"), ids)))
    return results


def prove(commit, folder, jobs):
    tree = Path(folder) / "manager"
    git("worktree", "add", "-q", "--detach", "--force", str(tree), commit)
    try:
        zstd = tree / "third_party/zstd"
        if zstd.is_dir():
            zstd.rmdir()
        zstd.parent.mkdir(parents=True, exist_ok=True)
        zstd.symlink_to(ROOT / "third_party/zstd")
        sdk = Path(folder) / "sdk"
        if not sdk.exists():
            sdk.symlink_to((ROOT.parent / "sdk").resolve())
        ids, programs = changed_tests(commit, (tree / "Makefile").read_text())
        old_code(commit, tree)
        return verdict(run(tree, ids, programs, jobs))
    finally:
        git("worktree", "remove", "--force", str(tree))


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n", maxsplit=1)[0])
    parser.add_argument("before")
    parser.add_argument("after")
    parser.add_argument("--jobs", type=int, default=4)
    args = parser.parse_args()
    if not args.before.strip("0"):
        print("fix_proof: a new branch, nothing to compare with")
        return 0
    wrong = 0
    for commit in git("rev-list", "--no-merges", "--reverse", f"{args.before}..{args.after}").decode().split():
        files = git("diff-tree", "--no-commit-id", "--name-only", "-r", commit).decode().split("\n")
        if not any(name.startswith(CODE) for name in files) or not any(name.startswith("tests/") for name in files):
            continue  # no code, or none of its own test: check_fix_tests.py's
        title = git("log", "-1", "--format=%h %s", commit).decode().strip()
        why = git("log", "-1", "--format=%(trailers:key=No-proof,valueonly)", commit).decode().strip()
        if why:
            print(f"not proven: {title}: {why}", flush=True)
            continue
        with tempfile.TemporaryDirectory(prefix="fix-proof-") as folder:
            proven, said = prove(commit, folder, args.jobs)
        print(f"{'ok' if proven else 'FAILED'}: {title}: {said}", flush=True)
        wrong += not proven
    if wrong:
        print("fix_proof: FAILED: a test that passes without the fix guards nothing; change it, or end the "
              "commit's message with 'No-proof: <reason>'")
    return 1 if wrong else 0


if __name__ == "__main__":
    sys.exit(main())
