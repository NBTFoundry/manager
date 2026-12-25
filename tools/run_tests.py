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


def cases(suite):
    for item in suite:
        if isinstance(item, unittest.TestSuite):
            yield from cases(item)
        else:
            yield item


def groups(folder):
    """The test ids, by class in groups of GROUP; a lane's together: [[ids, ...one after the other]], and
    the quiet ones."""
    sys.path.insert(0, str(folder))
    by_class, lanes, quiet = {}, [[] for _ in LANES], []
    for case in cases(unittest.defaultTestLoader.discover(str(folder))):
        if type(case).__name__ == "_FailedTest":
            sys.exit(f"run_tests: {case.id()} cannot be loaded:\n{getattr(case, '_exception', '')}")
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
    parser.add_argument("--tests", type=Path, default=Path(__file__).resolve().parents[1] / "tests")
    args = parser.parse_args()
    index, count = (int(part) for part in args.shard.split("/"))
    if not 1 <= index <= count:
        parser.error("--shard is I/N, I from 1 to N")
    # By path as given: a mirror of the repository links tools/ (previous_tests.py of the SDK).
    folder = Path(os.path.abspath(args.tests))
    todo, quiet = (part[index - 1::count] for part in groups(folder))
    if not todo:
        sys.exit("run_tests: no tests")
    start, failed, ran, skipped = time.monotonic(), [], 0, 0
    for work, jobs in ((todo, args.jobs), (quiet, 1)):
        with ThreadPoolExecutor(jobs) as pool:
            lines = list(pool.map(lambda line: [run(ids, folder) for ids in line], work))
        for ids, status, output, seconds in (result for line in lines for result in line):
            count_line = re.search(r"^Ran (\d+) test", output, re.M)
            ran += int(count_line[1]) if count_line else 0
            skipped += len(re.findall(r" \.\.\. skipped ", output))
            if status or not count_line:
                failed += re.findall(r"^(?:FAIL|ERROR): (.*)$", output, re.M) or [ids[0]]
                print(output, flush=True)
            else:
                print(f"ok {ids[0].rsplit('.', 1)[0]} ({len(ids)} tests, {seconds:.1f} s)", flush=True)
                for line in re.findall(r"^.* \.\.\. skipped .*$", output, re.M):
                    print(f"  {line}", flush=True)
    failed, unstable = again(failed, folder)
    for name in unstable:
        print(f"UNSTABLE: {name}: failed once, then passed {AGAIN} times by itself: find out why")
        if os.environ.get("GITHUB_ACTIONS"):
            print(f"::warning title=Unstable test::{name} failed once, then passed {AGAIN} times")
    print(f"Ran {ran} tests in {time.monotonic() - start:.0f} s, {skipped} skipped, "
          f"{len(unstable)} unstable, {len(failed)} failed")
    for name in failed:
        print(f"FAILED: {name}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
