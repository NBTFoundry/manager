# SPDX-License-Identifier: MPL-2.0
"""Bridge wire validation shared by signing tools; no signing keys here."""
import re

VERSION = re.compile(r"([1-9][0-9]{0,4})\.(0|[1-9][0-9]{0,4})\Z")
NAME = re.compile(r"[a-z][a-z0-9-]{0,23}\Z")
CURRENT = ("1.27|show,status,live-settings,most,gamepad,controller,files,hold,car-data,net,runner,diag,service,companion,touch,mic,panel,someip,dsi,accessory,wifi,spp,tap,capture,hud,number-keys",)  # nbt_bridge_current
# One rule of a MOST policy (src/model/most_policy.cpp, docs/most-bridge.md).
MOST_RULE = re.compile(r"(?:(?:rx|tx):\*\.\*\.\*|(?:rx|tx):[0-9A-F]{2}\.(?:\*|[0-9A-F]{2})\.(?:\*|[0-9A-F]{3})"
                       r"|ctl:[0-9A-F]{2}\.[0-9A-F]{2}|sub:[0-9A-F]{2}\.[0-9A-F]{2}\.[0-9A-F]{3})\Z")
MOST_MAX, MOST_RULES, MOST_CONTROLS = 640, 48, 16
# A files policy (src/model/files_policy.cpp, docs/files-bridge.md).
FILES_EXTENSION = re.compile(r"[a-z0-9]{1,8}\Z")
FILES_NUMBER = re.compile(r"[1-9][0-9]{0,4}\Z")
FILES_MAX, FILES_EXTENSIONS, FILES_FILE_MIB, FILES_QUOTA_MIB = 160, 16, 4096, 65536
# A car-data policy (src/model/cds_policy.cpp) and a network policy (src/model/net_policy.cpp).
CDS_NAME = re.compile(r"[A-Za-z0-9_]+(?:\.[A-Za-z0-9_]+)+\Z")
CDS_MAX, CDS_NAMES, CDS_NAME_MAX = 255, 16, 64
NET_RULE = re.compile(r"tcp:([1-9][0-9]{0,4})@((?:uap0|wfd0)(?:\+(?:uap0|wfd0))?)\Z")
NET_MAX, NET_RULES = 96, 4
# A diagnostics policy (src/model/diag_policy.cpp, docs/diag-bridge.md).
DIAG_CLASSES = ("read", "codes", "mhd-monitor", "clear", "control", "mhd-control", "drive")
DIAG_MAX, DIAG_RULES = 160, 12
# A SOME/IP policy (src/model/someip_policy.cpp, docs/someip-bridge.md).
SOMEIP_UNITS = ("kombi",)
SOMEIP_METHOD = re.compile(r"([0-7][0-9a-f]{3})(?:-([0-7][0-9a-f]{3}))?\Z")
SOMEIP_MAX, SOMEIP_RULES, SOMEIP_RANGES = 160, 8, 8
# A DSI policy (src/model/dsi_policy.cpp, docs/dsi-bridge.md).
DSI_NAME = re.compile(r"[A-Za-z0-9_]{1,40}\.[A-Za-z0-9_]{1,40}\Z")
DSI_VERSION = re.compile(r"(0|[1-9][0-9]{0,2})\.(0|[1-9][0-9]{0,2})\Z")
DSI_ID = re.compile(r"(0|[1-9a-f][0-9a-f]{0,7})(?:-(0|[1-9a-f][0-9a-f]{0,7}))?\Z")
DSI_MAX, DSI_RULES, DSI_RANGES = 320, 6, 8
DSI_MOST = "MOSTSubSystem.DSYSMOSTServer"  # capability most has it


def version(text):
    match = VERSION.fullmatch(text)
    if not match or any(int(x) > 65535 for x in match.groups()):
        raise ValueError("bridge version must be canonical major.minor (1..65535, 0..65535)")
    return tuple(int(x) for x in match.groups())


def caps(text):
    names = text.split(",") if text else []
    if len(text) > 255 or len(set(names)) != len(names) or not all(NAME.fullmatch(n) for n in names):
        raise ValueError("invalid or duplicate bridge capability")
    return set(names)


def most_policy(text):
    """Validates a MOST policy as the C parser does; returns it unchanged."""
    rules = text.split(",")
    if (not text or len(text) > MOST_MAX or len(rules) > MOST_RULES or len(set(rules)) != len(rules) or
            not all(MOST_RULE.fullmatch(r) for r in rules) or
            sum(r.startswith("ctl:") for r in rules) > MOST_CONTROLS or
            sum(r.startswith("sub:") for r in rules) > 32 or
            any(r.startswith("sub:01.") for r in rules) or
            any(r.startswith("sub:") and r.rsplit(".", 1)[1] in ("000", "001", "002") for r in rules)):
        raise ValueError("invalid MOST policy (see docs/most-bridge.md)")
    receivers = [r[3:].split(".") for r in rules if r.startswith("rx:")]
    for rule in rules:
        if rule.startswith("sub:"):
            fields = rule[4:].split(".")
            if not any(all(a == "*" or a == b for a, b in zip(rx, fields)) for rx in receivers):
                raise ValueError("MOST subscription needs rx coverage")
    return text


def files_policy(text):
    """Validates a files policy as the C parser does; returns it unchanged."""
    parts = text.split("|")
    marks = None
    if len(parts) == 4 and parts[3].startswith("folders="):  # docs/files-bridge.md, game folders
        marks = parts[3][len("folders="):].split(",")
        parts = parts[:3]
    if len(text) > FILES_MAX or len(parts) != 3:
        raise ValueError("invalid files policy: extensions|largest file MiB|quota MiB[|folders=ext,...]")
    extensions = parts[0].split(",")
    if (not 1 <= len(extensions) <= FILES_EXTENSIONS or len(set(extensions)) != len(extensions) or
            not all(FILES_EXTENSION.fullmatch(e) for e in extensions) or
            not all(FILES_NUMBER.fullmatch(n) for n in parts[1:])):
        raise ValueError("invalid files policy (see docs/files-bridge.md)")
    if marks is not None and (not marks or len(set(marks)) != len(marks) or
                              not all(m in extensions for m in marks)):
        raise ValueError("files policy: folders= names declared extensions, each once")
    largest, quota = int(parts[1]), int(parts[2])
    if largest > FILES_FILE_MIB or quota > FILES_QUOTA_MIB or quota < largest:
        raise ValueError("files policy limits: largest file 1-4096 MiB, quota 1-65536 MiB and at least the largest file")
    return text


def cds_policy(text):
    """Validates a car-data policy as the C parser does; returns it unchanged."""
    names = text.split(",")
    if (not text or len(text) > CDS_MAX or len(names) > CDS_NAMES or len(set(names)) != len(names) or
            not all(3 <= len(n) <= CDS_NAME_MAX and CDS_NAME.fullmatch(n) for n in names)):
        raise ValueError("invalid car-data policy: 1-16 unique dotted names of 3-64 [A-Za-z0-9_.]")
    return text


def net_policy(text):
    """Validates a network policy as the C parser does; returns it unchanged."""
    rules = [NET_RULE.fullmatch(r) for r in text.split(",")]
    ports = [int(m.group(1)) for m in rules if m]
    if (not text or len(text) > NET_MAX or len(rules) > NET_RULES or not all(rules) or
            any(p > 65535 for p in ports) or len(set(ports)) != len(ports) or
            any(m.group(2) in ("uap0+uap0", "wfd0+wfd0") for m in rules)):
        raise ValueError("invalid network policy: tcp:<port>@uap0|wfd0[+...], at most 4 distinct ports")
    return text


def tap_policy(text):
    """include/nbt/tap_policy.h: 1-4 distinct <udp|tcp>:<port>@<interface> rules."""
    rules = text.split(",")
    seen = set()
    for rule in rules:
        m = re.fullmatch(r"(udp|tcp):([1-9][0-9]{0,4})@([a-z][a-z0-9]{0,14})", rule)
        if not m or int(m.group(2)) > 65535 or m.groups() in seen:
            raise ValueError("tap policy must be <udp|tcp>:<port>@<interface>[,...], ports 1-65535, distinct")
        seen.add(m.groups())
    if not text or len(text) > 96 or len(rules) > 4:
        raise ValueError("tap policy has 1-4 rules and at most 96 bytes")
    return text


def diag_policy(text):
    """Validates a diagnostics policy as the C parser does; returns it unchanged."""
    def valid(rule):
        ecu, _, classes = rule.partition(":")
        names = classes.split("+")
        order = [DIAG_CLASSES.index(n) for n in names if n in DIAG_CLASSES]
        return (re.fullmatch(r"[0-9a-f]{2}", ecu) is not None and len(order) == len(names)
                and order == sorted(set(order))
                and ("drive" not in names or "clear" in names or "control" in names))
    rules = text.split(",") if text else []
    ecus = [int(r[:2], 16) for r in rules if valid(r)]
    if (not text or len(text) > DIAG_MAX or len(rules) > DIAG_RULES or len(ecus) != len(rules) or
            ecus != sorted(set(ecus))):
        raise ValueError("invalid diagnostics policy: <ecu hex>:read[+codes][+mhd-monitor][+clear]"
                         "[+control][+mhd-control][+drive],... ECUs ascending, at most 12; drive with clear or control")
    return text


def someip_policy(text):
    """Validates a SOME/IP policy as the C parser does; returns it unchanged."""
    def methods(text):
        if text == "*":
            return True
        ranges = []
        for item in text.split("+"):
            match = SOMEIP_METHOD.fullmatch(item)
            if not match:
                return False
            first = int(match.group(1), 16)
            last = int(match.group(2), 16) if match.group(2) else first
            if match.group(2) and last <= first:
                return False
            if ranges and first <= ranges[-1][1] + 1:
                return False
            ranges.append((first, last))
        return 0 < len(ranges) <= SOMEIP_RANGES

    keys = []
    rules = text.split(",") if text else []
    for rule in rules:
        parts = rule.split(":")
        if (len(parts) != 3 or parts[0] not in SOMEIP_UNITS or not re.fullmatch(r"[0-9a-f]{4}", parts[1])
                or parts[1] == "ffff" or not methods(parts[2])):
            break
        keys.append((SOMEIP_UNITS.index(parts[0]), int(parts[1], 16)))
    if (not text or len(text) > SOMEIP_MAX or len(rules) > SOMEIP_RULES or len(keys) != len(rules)
            or keys != sorted(set(keys))):
        raise ValueError("invalid SOME/IP policy: <unit>:<service hex>:<methods>,... with methods * or "
                         "<hex>[-<hex>]+..., ascending; units: " + ", ".join(SOMEIP_UNITS))
    return text


def dsi_policy(text):
    """Validates a DSI policy as the C parser does; returns it unchanged."""
    def ids(text):
        if text == "-":
            return True
        ranges = []
        for item in text.split("+"):
            match = DSI_ID.fullmatch(item)
            if not match:
                return False
            first = int(match.group(1), 16)
            last = int(match.group(2), 16) if match.group(2) else first
            if match.group(2) and last <= first:
                return False
            if ranges and first <= ranges[-1][1] + 1:
                return False
            ranges.append((first, last))
        return 0 < len(ranges) <= DSI_RANGES

    names = []
    rules = text.split(",") if text else []
    for rule in rules:
        parts = rule.split(":")
        version = DSI_VERSION.fullmatch(parts[1]) if len(parts) == 4 else None
        if (not version or not DSI_NAME.fullmatch(parts[0]) or parts[0] == DSI_MOST
                or any(int(v) > 255 for v in version.groups()) or not ids(parts[2]) or not ids(parts[3])):
            break
        names.append(parts[0].encode())
    if (not text or len(text) > DSI_MAX or len(rules) > DSI_RULES or len(names) != len(rules)
            or names != sorted(set(names))):
        raise ValueError("invalid DSI policy: <role>.<interface>:<major>.<minor>:<requests>:<notifications>,... "
                         "with ids - or <hex>[-<hex>]+..., ascending, names in byte order, not " + DSI_MOST)
    return text


def requirement(ver, uses, optional, most="", files="", cds="", net="", diag="", someip="", dsi="", tap=""):
    if ver is None:
        if uses or optional or most or files or cds or net or diag or someip or dsi or tap:
            raise ValueError("bridge capabilities require --bridge")
        return ""
    major, minor = version(ver)
    if major == 1 and minor < 2 and any(r.startswith("sub:") for r in most.split(",")):
        raise ValueError("MOST subscriptions require bridge 1.2")
    if major == 1 and minor < 9 and any(
            r.startswith("tx:") and (r.startswith("tx:*") or r.rsplit(".", 1)[1] in ("000", "001", "002"))
            for r in most.split(",") if most):
        raise ValueError("sending to any FBlock or a reserved function requires bridge 1.9")
    required, wanted = caps(uses), caps(optional)
    if required & wanted:
        raise ValueError("required and optional bridge capabilities overlap")
    if ("most" in required | wanted) != bool(most):
        raise ValueError("a MOST policy (--bridge-most) is required exactly when most is declared")
    if ("files" in required | wanted) != bool(files):
        raise ValueError("a files policy (--bridge-files) is required exactly when files is declared")
    if files and major == 1 and minor < 5:
        raise ValueError("files requires bridge 1.5")
    if ("car-data" in required | wanted) != bool(cds):
        raise ValueError("a car-data policy (--bridge-cds) is required exactly when car-data is declared")
    if ("net" in required | wanted) != bool(net):
        raise ValueError("a network policy (--bridge-net) is required exactly when net is declared")
    if (cds or net) and major == 1 and minor < 6:
        raise ValueError("car-data and net require bridge 1.6")
    if ("diag" in required | wanted) != bool(diag):
        raise ValueError("a diagnostics policy (--bridge-diag) is required exactly when diag is declared")
    if diag and major == 1 and minor < 8:
        raise ValueError("diag requires bridge 1.8")
    if diag.count(",") >= 8 and major == 1 and minor < 20:
        raise ValueError("more than 8 diagnostics rules require bridge 1.20")
    if re.search(r"[:+](control|drive)\b", diag) and major == 1 and minor < 9:
        raise ValueError("diag control and drive require bridge 1.9")
    if re.search(r"[:+]mhd-monitor\b", diag) and major == 1 and minor < 24:
        raise ValueError("diag mhd-monitor requires bridge 1.24")
    if re.search(r"[:+]mhd-control\b", diag) and major == 1 and minor < 27:
        raise ValueError("diag mhd-control requires bridge 1.27")
    if "service" in required | wanted and ((major == 1 and minor < 9) or "show" not in required | wanted):
        raise ValueError("service requires bridge 1.9 and show (docs/service-bridge.md)")
    if "touch" in required | wanted and (
            (major == 1 and minor < 10)
            or not ("show" in required | wanted or ("hold" in required | wanted and minor >= 14))):
        raise ValueError("touch requires bridge 1.10 and show, or bridge 1.14 and hold")
    if "mic" in required | wanted and (
            (major == 1 and minor < 16) or not ({"show", "hold"} & (required | wanted))):
        raise ValueError("mic requires bridge 1.16 and show or hold")
    if "panel" in required | wanted and ((major == 1 and minor < 17) or "hold" not in required | wanted):
        raise ValueError("panel requires bridge 1.17 and hold")
    if ("someip" in required | wanted) != bool(someip):
        raise ValueError("a SOME/IP policy (--bridge-someip) is required exactly when someip is declared")
    if someip and major == 1 and minor < 18:
        raise ValueError("someip requires bridge 1.18")
    if ("dsi" in required | wanted) != bool(dsi):
        raise ValueError("a DSI policy (--bridge-dsi) is required exactly when dsi is declared")
    if dsi and major == 1 and minor < 19:
        raise ValueError("dsi requires bridge 1.19")
    if "accessory" in required | wanted and major == 1 and minor < 19:
        raise ValueError("accessory requires bridge 1.19")
    for name in ("wifi", "spp"):
        if name in required | wanted and major == 1 and minor < 21:
            raise ValueError(f"{name} requires bridge 1.21")
    if ("tap" in required | wanted) != bool(tap):
        raise ValueError("a tap policy (--bridge-tap) is required exactly when tap is declared")
    if tap and major == 1 and minor < 21:
        raise ValueError("tap requires bridge 1.21")
    if "hud" in required | wanted and major == 1 and minor < (26 if "runner" in required | wanted else 25):
        raise ValueError("hud requires bridge 1.25, or 1.26 with runner")
    if "capture" in required | wanted and ((major == 1 and minor < 22) or "panel" not in required | wanted):
        raise ValueError("capture requires bridge 1.22 and panel")
    if "number-keys" in required | wanted and "show" not in required | wanted:
        raise ValueError("number-keys requires show")
    if "companion" in required | wanted and major == 1 and minor < 9:
        raise ValueError("companion requires bridge 1.9 (docs/companion-bridge.md)")
    # A module's or guest's page goes through the runner, from bridge 1.11.
    if "companion" in required | wanted and "runner" in required | wanted and major == 1 and minor < 11:
        raise ValueError("companion with runner requires bridge 1.11 (docs/companion-bridge.md)")
    # A payload built without the QNX SDP cannot run without the runner.
    if "runner" in wanted:
        raise ValueError("runner is required (--bridge-uses), never optional")
    if "runner" in required and major == 1 and minor < 7:
        raise ValueError("runner requires bridge 1.7")
    text = f"bridge={ver}\nbridge-uses={uses}\nbridge-optional={optional}\n"
    text += f"bridge-most={most_policy(most)}\n" if most else ""
    text += f"bridge-files={files_policy(files)}\n" if files else ""
    text += f"bridge-cds={cds_policy(cds)}\n" if cds else ""
    text += f"bridge-net={net_policy(net)}\n" if net else ""
    text += f"bridge-diag={diag_policy(diag)}\n" if diag else ""
    text += f"bridge-someip={someip_policy(someip)}\n" if someip else ""
    text += f"bridge-dsi={dsi_policy(dsi)}\n" if dsi else ""
    return text + (f"bridge-tap={tap_policy(tap)}\n" if tap else "")


def provider(values):
    previous = 0
    if len(values) > 2:
        raise ValueError("at most two bridge majors")
    for text in values:
        ver, sep, names = text.partition("|")
        if not sep:
            raise ValueError("manager bridge must be major.minor|capabilities")
        major, _ = version(ver)
        if major <= previous:
            raise ValueError("bridge majors must be unique and increasing")
        caps(names)
        previous = major
    return "".join(f"bridge={v}\n" for v in values)
