#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Every way a crash report says a run ended must pass the phone app's rules, which drop a report
whose `Ended:` they do not know (mobile-app src/crash/rules.json, shared with crash-intake).

usage: check_crash_rules.py [RULES.JSON]     default: ../mobile-app's
"""
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
# The sources that say it, and how each text starts there.
SOURCES = (("src/log/crash_ending.cpp", ("stopped: ", "ended by ", "exited with ")),
           ("src/launcher/gui_watch.cpp", ("manager GUI ", "manager worker ")),
           ("src/launcher/supervisor.cpp", ("manager worker start", "manager GUI start")))
WORKER = "src/launcher/manager_worker.cpp"
LITERAL = re.compile(r'((?:"(?:[^"\\\n]|\\.)*"|NBT_[A-Z_]+_TEXT)(?:\s*(?:"(?:[^"\\\n]|\\.)*"|NBT_[A-Z_]+_TEXT))*)')


def literals(path, macros):
    """The string literals of a source, joined as the compiler does."""
    for run in LITERAL.findall(path.read_text()):
        text = re.sub(r"NBT_[A-Z_]+_TEXT", lambda m: macros[m.group()], run)
        yield "".join(re.findall(r'"((?:[^"\\]|\\.)*)"', text)).replace('\\"', '"')


def filled(text):
    """One report's text for a format; QNX's words for EIO hold a slash."""
    return text.replace("%d%s%s%s", "11 (SIGSEGV)").replace("%d", "11").replace("%s", "I/O error")


def endings(root=ROOT):
    macros = dict(pair for header in sorted((root / "include/nbt").rglob("*.h"))
                  for pair in re.findall(r'#define (NBT_[A-Z_]+_TEXT) ("[^"]*")', header.read_text()))
    found = []
    for name, starts in SOURCES:
        texts = [text for text in literals(root / name, macros) if text.startswith(starts)]
        if not texts:
            raise SystemExit(f"check_crash_rules: no ending found in {name}")
        for text in texts:
            if text == "manager worker %s":
                worker = [t for t in literals(root / WORKER, macros)
                          if t.startswith(("terminated by", "exited with", "lost ("))]
                found += [f"manager worker {filled(each)}" for each in worker]
            else:
                found.append(filled(text))
    return sorted(set(found))


def unknown(rules, texts):
    ended = re.compile(rules["headers"]["Ended"]["pattern"])
    lines = [re.compile(pattern) for pattern in rules["diagnosticPatterns"]]
    bad = [text for text in texts if not ended.match(text)]
    for text in texts:
        line = f"--- 2027-01-01 12:00:00 {text}"
        if not text.startswith("manager ") and not any(pattern.match(line) for pattern in lines):
            bad.append(line)
    return bad


def main():
    path = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT.parent / "mobile-app/src/crash/rules.json"
    texts = endings()
    bad = unknown(json.loads(path.read_text()), texts)
    for text in bad:
        print(f"check_crash_rules: the phone app drops a report with: {text}", file=sys.stderr)
    if bad:
        return 1
    print(f"check_crash_rules: OK, {len(texts)} endings")
    return 0


if __name__ == "__main__":
    sys.exit(main())
