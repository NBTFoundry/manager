#!/usr/bin/python3
# SPDX-License-Identifier: MPL-2.0
"""A stand-in for /opt/sys/bin/LayerManagerControl in host tests.

State (JSON at NBT_FAKE_LM_STATE): the render order of layer 0x80000000,
surface visibility, the surfaces with a window (`windows`, default the
manager's and the application's) and after how many `get surface` queries
they exist. Each call is logged to NBT_FAKE_LM_LOG as "<ppid> <args>".
NBT_FAKE_LM_HANG_S makes calls wait that long first (only those whose
arguments start with NBT_FAKE_LM_HANG_ON, if set), as LayerManager answered
nothing for 28 s after a boot on the car (dev79); `hang_s` and `hang_on` in the
state do the same from when a test writes them, and with `hang_after` only once, for the call right
after one whose arguments start with that. In the state, `layer_hang_s`
delays each `get layer`, `layer_fails` makes it answer nothing (status 1) and
`unplaceable` lists surfaces a render order leaves out and `native` gives a
surface's native surface (default 4242). `dump surface 256 to <file>` writes a
1440x540 32-bit BMP, bottom row first, each row's bytes its row from the top
modulo 200 plus one (`dump_fails`: status 1, no file).
`linger_s` in the state (or NBT_FAKE_LM_LINGER_S) makes a call answer, close its output and end
only that many seconds later: what the manager cannot see coming, as its read of the answer
is over. Only calls whose arguments start with `linger_on` (NBT_FAKE_LM_LINGER_ON), if set, and
with `linger_once` (a file's path) only the one call that removes that file. Each such call adds
its pid to <state>.lingering.
The output formats are those NBT-AAD parses on the car."""
import json
import os
import sys
import time

state_path = os.environ["NBT_FAKE_LM_STATE"]
with open(state_path) as handle:
    state = json.load(handle)
args = sys.argv[1:]


def hangs():
    if not " ".join(args).startswith(state.get("hang_on", os.environ.get("NBT_FAKE_LM_HANG_ON", ""))):
        return False
    if "hang_after" not in state:
        return True
    try:
        with open(os.environ["NBT_FAKE_LM_LOG"]) as log:
            before = log.read().splitlines()[-1].split(" ", 1)[1]
    except (OSError, IndexError):
        return False
    if not before.startswith(state["hang_after"]) or os.path.exists(state_path + ".hung"):
        return False
    open(state_path + ".hung", "w").close()
    return True


hang = hangs()
with open(os.environ["NBT_FAKE_LM_LOG"], "a") as log:
    log.write("%d %s\n" % (os.getppid(), " ".join(args)))
if os.environ.get("NBT_FAKE_LM_ENV_LOG"):
    with open(os.environ["NBT_FAKE_LM_ENV_LOG"], "a") as env_log:
        env_log.write("LD_PRELOAD=%s\n" % ("present" if "LD_PRELOAD" in os.environ else "absent"))
if hang:
    time.sleep(float(state.get("hang_s", os.environ.get("NBT_FAKE_LM_HANG_S", "0"))))
print("unknown symbol: kdMain referenced from libKD.so.1", file=sys.stderr)
if args[:2] == ["get", "layer"]:
    time.sleep(float(state.get("layer_hang_s", 0)))
    if state.get("layer_fails"):
        sys.exit(1)
if args[:2] == ["get", "surface"]:
    # Counted beside the state: a query that wrote the state would put back the order it read
    # over one a test wrote meanwhile (test_gui_leaves_android_auto_alone, CI, 25 Dec).
    with open(state_path + ".queries", "ab") as count:
        count.write(b".")
        count.flush()
        queries = os.fstat(count.fileno()).st_size
    bound = (int(args[2]) in state.get("windows", [1290, 1291])
             and queries >= state.get("bound_after", 1))
    native = state.get("native", {}).get(args[2], 4242)  # a new window: another number
    print("surface %s:\n    - native surface:       %s" % (args[2], native if bound else 4294967295))
elif args == ["get", "surfaces"]:  # the EntryNav2's: those with a window
    listed = state.get("windows", [1290, 1291])
    print("%d Surface(s):\n%s" % (len(listed), "".join("- Surface %d (0x%x)\n" % (i, i) for i in listed)))
elif args == ["get", "screen", "0"]:
    print("screen 0 (0x0)\n---------------------------------------\n"
          "    - resolution:           x=1440, y=540")
elif args == ["get", "layer", "0x80000000"]:
    order = "".join(" %d(0x%x)," % (surface, surface) for surface in state["order"])
    print("layer 2147483648 (0x80000000)\n    - surface render order:%s" % order)
elif args[:5] == ["set", "layer", "0x80000000", "render", "order"]:
    # `unplaceable`: surfaces LayerManager leaves out of an order.
    state["order"] = [int(item, 16) for item in args[5].split(",")
                      if int(item, 16) not in state.get("unplaceable", [])]
elif args[:3] == ["dump", "surface", "256"] and args[3:4] == ["to"]:
    if state.get("dump_fails"):
        sys.exit(1)
    import struct
    width, height = 1440, 540
    row = width * 4
    header = (b"BM" + struct.pack("<IHHI", 54 + row * height, 0, 0, 54) +
              struct.pack("<IiiHHIIiiII", 40, width, height, 1, 32, 0, row * height, 0, 0, 0, 0))
    with open(args[4], "wb") as out:
        out.write(header + b"".join(bytes([(height - 1 - r) % 200 + 1]) * row
                                    for r in range(height)))
elif args[:2] == ["set", "surface"] and args[3] == "visibility":
    state["visible"][args[2]] = int(args[4])
# Atomic, so a test reading the state never sees it half written. A query
# leaves the file alone: a slow one would otherwise put back the state it read
# over one a test wrote meanwhile.
if args[:1] == ["set"]:
    with open(state_path + ".next", "w") as handle:
        json.dump(state, handle)
    os.replace(state_path + ".next", state_path)


def lingers():
    if not " ".join(args).startswith(state.get("linger_on", os.environ.get("NBT_FAKE_LM_LINGER_ON", ""))):
        return False
    if "linger_once" not in state:
        return True
    try:
        os.unlink(state["linger_once"])
    except OSError:
        return False
    return True


linger = float(state.get("linger_s", os.environ.get("NBT_FAKE_LM_LINGER_S", "0")))
if linger > 0 and lingers():
    with open(state_path + ".lingering", "a") as pids:
        pids.write("%d\n" % os.getpid())
    sys.stdout.flush()
    sys.stderr.flush()
    closed = os.open(os.devnull, os.O_WRONLY)  # the manager reads the end of the answer
    os.dup2(closed, 1)
    os.dup2(closed, 2)
    time.sleep(linger)
