#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""The record of the simulator's check, without which nothing is released.

    python3 tools/simulator_check.py digest               # what this commit ships
    python3 tools/simulator_check.py record <report.md>   # `nbt-sim release-check --record` does it
    python3 tools/simulator_check.py verify               # release.yml, before signing

The simulator needs BMW's files, so it runs on a maintainer's machine, never in CI. It writes
release/simulator-check.txt: a digest of everything a release is built from, and each unit's
result. release.yml computes the digest of the tagged commit; one changed source line after the
check, and it does not sign.
"""
import hashlib
from pathlib import Path
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parent.parent
RECORD = ROOT / "release" / "simulator-check.txt"
UNITS = ("NBT EVO", "NBT", "EntryNav2")
# Not in any release: documents, tests, the workflows (they are checked by running).
APART = re.compile(r"(docs|tests|\.github|\.claude|ci|LICENSES|legal)/|release/(notes/|changed-tests\.txt|"
                   r"simulator-check\.txt)|tools/(simulator_check|run_tests|pre_commit|check_[a-z_]+|stack_report)\.py|"
                   r"[^/]*\.md$|\.(git|clang|pre-commit)[^/]*$")


def git(*args):
    return subprocess.run(["git", "-C", ROOT, *args], check=True, capture_output=True).stdout


def digest():
    """Every tracked file a release is built from, at HEAD: mode, content, path (sdk.ref names the SDK)."""
    found = hashlib.sha256()
    for entry in git("ls-tree", "-r", "-z", "HEAD").split(b"\0"):
        if entry and not APART.match(entry.split(b"\t", 1)[1].decode()):
            found.update(entry + b"\0")
    return found.hexdigest()


def results(report):
    """{unit: version line} and the steps of a release-check report; exits on one that is not a full pass."""
    text = Path(report).read_text(encoding="utf-8")
    units = re.findall(r"^- (NBT EVO|NBT|EntryNav2): (NBT Manager \S+)", text, re.M)
    steps = re.findall(r"^\| ([a-z][a-z0-9-]*) \| (\S+) \|", text, re.M)
    missing = [unit for unit in UNITS if unit not in dict(units)]
    sweeps = {f"{target}-{part}" for target in ("evo", "nbt", "entrynav2") for part in ("gate", "sweep")}
    absent = sorted(sweeps - {name for name, _ in steps})
    bad = [name for name, result in steps if result != "pass"]
    if missing or absent or bad or not re.search(r"^PASSED$", text, re.M):
        sys.exit(f"simulator_check: not a full pass: units missing {missing}, steps missing {absent}, failed {bad}")
    return units, steps


def record(report, sources):
    units, steps = results(report)
    if sources != digest():
        sys.exit("simulator_check: HEAD's sources are not the ones that were checked: run the check again")
    lines = ["# Written by `nbt-sim release-check --record` (simulator), checked by release.yml",
             "# (tools/simulator_check.py). Never by hand: a change of the sources needs a new check.",
             f"sources={sources}"]
    lines += [f"unit={unit}: {version}" for unit, version in units]
    lines += [f"pass={name}" for name, _ in steps]
    RECORD.write_text("\n".join(lines) + "\n", encoding="utf-8")
    print(f"simulator_check: {RECORD} written: commit it before the tag")


def verify():
    text = RECORD.read_text(encoding="utf-8") if RECORD.exists() else ""
    checked = re.search(r"^sources=([0-9a-f]{64})$", text, re.M)
    units = re.findall(r"^unit=(NBT EVO|NBT|EntryNav2): ", text, re.M)
    if not checked or sorted(units) != sorted(UNITS):
        sys.exit("simulator_check: no record of a full simulator check (nbt-sim release-check --record)")
    if checked[1] != digest():
        sys.exit("simulator_check: the sources changed since the simulator's check: "
                 "run nbt-sim release-check --record again and commit the record")
    print("simulator_check: OK, these sources passed on " + ", ".join(UNITS))


def main():
    command, *rest = sys.argv[1:] or [""]
    if command == "digest" and not rest:
        print(digest())
    elif command == "record" and len(rest) in (1, 2):
        record(rest[0], rest[1] if len(rest) == 2 else digest())
    elif command == "verify" and not rest:
        verify()
    else:
        sys.exit(__doc__)


if __name__ == "__main__":
    main()
