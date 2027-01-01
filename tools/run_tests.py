#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Every Python test of tests/, side by side (`make test`): most of their time is waiting.

    python3 tools/run_tests.py [--jobs N] [--shard I/N] [--tests DIR]

Each group of tests runs in a process of its own. A group's output is shown when it fails; the
end names the failures. --shard runs one part of N of the groups (CI's jobs). A test that cannot
be loaded fails, and so does a run that found none.

A test that failed runs again by itself at the end: it must pass AGAIN times in a row, and is
then named as unstable (a warning on GitHub), never silently passed. One failure more fails the
run, so a fault that shows each time, or one time in a few, still stops a release.

Before a release (--release, or NBT_RELEASE_TESTS=1: release.yml sets it) nothing is let through:
an unstable test fails the run, and so does a test that was skipped, unless
release/allowed-skips.txt names it with the reason. Any other run lists both at its end.

Against the last release's tests (NBT_PREVIOUS_TESTS=<tag>, the SDK's tools/previous_tests.py) a
test that release/changed-tests.txt names for that tag (tests/<file>.py::<Class>.<test>) is left
out, in the classes that inherit it too: that one test was meant to change, the rest of its file still has to pass.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import re
import subprocess
import sys
import time
import unittest

GROUP = 6  # tests of one class per process
AGAIN = 5  # times in a row a test that failed must pass by itself
# Tests that share something outside their temporary folder run one after the other, in a lane
# beside the rest: the USB lease in /tmp (one per user), the fake gateways' loopback addresses.
LANES = (re.compile(r"test_phone_(usb|access)|accessory|usb_in_use"), re.compile(r"diag"))
# Tests of how fast something is drawn or answered: after the rest, on a quiet machine.
QUIET = re.compile(r"CarScreenTests|redraws_follow_the_knob|answers_while_a_package_is_verified")
SKIP = re.compile(r"^(\w+ \([\w.]+\))(?:\n.*)? \.\.\. skipped (.*)$", re.M)  # with a docstring: two lines
ALLOWED = re.compile(r"([\w.]+):\s+(\S.*)")  # release/allowed-skips.txt
CHANGED = re.compile(r"(v\S+)\s+tests/(\w+)\.py::(\w+\.\w+):\s+(\S.*)")  # release/changed-tests.txt, one test


def cases(suite):
    for item in suite:
        if isinstance(item, unittest.TestSuite):
            yield from cases(item)
        else:
            yield item


def listed(path, line):
    """The lines of a list in release/ (`line`'s groups each); blank lines and # comments apart."""
    found = []
    for number, text in enumerate(path.read_text(encoding="utf-8").splitlines() if path.exists() else [], 1):
        if text.strip() and not text.startswith("#"):
            match = line.fullmatch(text.strip())
            if not match and line is ALLOWED:
                sys.exit(f"{path}:{number}: not '<module>.<Class>.<test>: <reason>'")
            found += [match.groups()] if match else []
    return found


def meant(folder):
    """{test id: reason} of the tests the last release's copy holds and this release meant to change."""
    tag = os.environ.get("NBT_PREVIOUS_TESTS", "")
    return {f"{module}.{test}": reason for at, module, test, reason
            in listed(folder.parent / "release" / "changed-tests.txt", CHANGED) if at == tag}


def written(case):
    """The id under the class the test is written in: a class that inherits it runs the same test."""
    name = case.id().rsplit(".", 1)[1]
    for base in type(case).__mro__:
        if name in vars(base):
            return f"{base.__module__}.{base.__qualname__}.{name}"
    return case.id()


def groups(folder, left_out=()):
    """The test ids, by class in groups of GROUP; a lane's together: [[ids, ...one after the other]], and
    the quiet ones."""
    sys.path.insert(0, str(folder))
    by_class, lanes, quiet = {}, [[] for _ in LANES], []
    for case in cases(unittest.defaultTestLoader.discover(str(folder))):
        if type(case).__name__ == "_FailedTest":
            sys.exit(f"run_tests: {case.id()} cannot be loaded:\n{getattr(case, '_exception', '')}")
        if case.id() in left_out or written(case) in left_out:
            continue
        if QUIET.search(case.id()):
            quiet.append([[case.id()]])
            continue
        lane = next((lane for lane, mark in zip(lanes, LANES) if mark.search(case.id())), None)
        if lane is None:
            by_class.setdefault(case.id().rsplit(".", 1)[0], []).append(case.id())
        else:
            lane.append(case.id())
    # The lanes first: they take longest.
    found = [[[test] for test in lane] for lane in lanes if lane]
    for ids in by_class.values():
        found += [[ids[at:at + GROUP]] for at in range(0, len(ids), GROUP)]
    return found, quiet


def run(ids, folder):
    start = time.monotonic()
    done = subprocess.run([sys.executable, "-m", "unittest", "-v", *ids], cwd=folder.parent,
                          env=dict(os.environ, PYTHONPATH=str(folder)), stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT, text=True, errors="replace", check=False)
    return ids, done.returncode, done.stdout, time.monotonic() - start


def test_id(name):
    """unittest's "test_x (module.Class.test_x)" as the id it runs; None for anything else."""
    found = re.fullmatch(r"(\w+) \(([\w.]+)\)", name)
    return found[2] if found and found[2].endswith("." + found[1]) else None


def again(failed, folder):
    """The failed tests run by themselves: those that fail once more, and the unstable ones."""
    still, unstable = [], []
    for name in dict.fromkeys(failed):
        test = test_id(name)
        for _ in range(AGAIN if test else 0):
            _, status, output, _ = run([test], folder)
            if status or not re.search(r"^Ran 1 test", output, re.M):
                print(output, flush=True)
                still.append(name)
                break
        else:
            (unstable if test else still).append(name)
    return still, unstable


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--jobs", type=int, default=max(4, (os.cpu_count() or 1) // 2))
    parser.add_argument("--shard", default="1/1")
    # Beside tools/ as it was called, never where a link leads: in the mirror of the previous release's
    # tests (previous_tests.py of the SDK) tools/ is a link, and the tests to run are the mirror's.
    parser.add_argument("--tests", type=Path, default=Path(os.path.abspath(__file__)).parents[1] / "tests")
    parser.add_argument("--release", action="store_true", default=os.environ.get("NBT_RELEASE_TESTS") == "1",
                        help="an unstable test, or a skipped one that is not allowed, fails the run")
    args = parser.parse_args()
    index, count = (int(part) for part in args.shard.split("/"))
    if not 1 <= index <= count:
        parser.error("--shard is I/N, I from 1 to N")
    folder = Path(os.path.abspath(args.tests))
    changed = meant(folder)
    todo, quiet = (part[index - 1::count] for part in groups(folder, changed))
    if not todo:
        sys.exit("run_tests: no tests")
    allowed = dict(listed(folder.parent / "release" / "allowed-skips.txt", ALLOWED))
    start, failed, ran, skipped = time.monotonic(), [], 0, []
    for work, jobs in ((todo, args.jobs), (quiet, 1)):
        with ThreadPoolExecutor(jobs) as pool:
            lines = list(pool.map(lambda line: [run(ids, folder) for ids in line], work))
        for ids, status, output, seconds in (result for line in lines for result in line):
            count_line = re.search(r"^Ran (\d+) test", output, re.M)
            ran += int(count_line[1]) if count_line else 0
            named = SKIP.findall(output)
            # One that is not a test's line (a module's, a class's own): never an allowed one.
            unnamed = len(re.findall(r" \.\.\. skipped ", output)) - len(named)
            skipped += named + [(f"something of {ids[0].rsplit('.', 1)[0]}", "see its output")] * unnamed
            if status or not count_line:
                failed += re.findall(r"^(?:FAIL|ERROR): (.*)$", output, re.M) or [ids[0]]
                print(output, flush=True)
            else:
                print(f"ok {ids[0].rsplit('.', 1)[0]} ({len(ids)} tests, {seconds:.1f} s)", flush=True)
                for line in re.findall(r"^.* \.\.\. skipped .*$", output, re.M):
                    print(f"  {line}", flush=True)
    failed, unstable = again(failed, folder)
    unexpected = [(name, why) for name, why in skipped if test_id(name) not in allowed]
    print(f"Ran {ran} tests in {time.monotonic() - start:.0f} s, {len(skipped)} skipped, "
          f"{len(unstable)} unstable, {len(failed)} failed")
    for test, reason in sorted(changed.items()):
        print(f"MEANT TO CHANGE: {test} of {os.environ['NBT_PREVIOUS_TESTS']} was not run: {reason}")
    for name, why in skipped:
        reason = allowed.get(test_id(name))
        print(f"SKIPPED: {name}: {why}: " + (f"allowed, {reason}" if reason else "not in release/allowed-skips.txt"))
    for name in unstable:
        print(f"UNSTABLE: {name}: failed once, then passed {AGAIN} times by itself: find out why")
        if os.environ.get("GITHUB_ACTIONS"):
            print(f"::warning title=Unstable test::{name} failed once, then passed {AGAIN} times")
    for name in failed:
        print(f"FAILED: {name}")
    if os.environ.get("GITHUB_ACTIONS"):
        for name, _ in unexpected:
            print(f"::warning title=Skipped test::{name} did not run")
    if os.environ.get("GITHUB_STEP_SUMMARY") and (failed or unstable or skipped):
        with open(os.environ["GITHUB_STEP_SUMMARY"], "a", encoding="utf-8") as summary:
            summary.write("### Tests that did not simply pass\n\n" + "".join(
                f"- {kind}: `{name}`\n" for kind, names in (("failed", failed), ("unstable", unstable),
                                                           ("skipped", [name for name, _ in skipped]))
                for name in names) + "\n")
    if args.release and (unstable or unexpected):
        print(f"run_tests: no release: {len(unstable)} unstable, {len(unexpected)} skipped and not allowed "
              "(docs/manager-release.md, \"Gates\")")
        return 1
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
