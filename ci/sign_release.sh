#!/usr/bin/env bash
# SPDX-License-Identifier: MPL-2.0
# Signs the release workflow's builds (.github/workflows/release.yml) with the
# manager key: one release per head unit, from the same version and sequence.
#
#   ci/sign_release.sh KEY UNSIGNED OUTPUT
#
# UNSIGNED holds the build job's unsigned components, armle-v7/ (NBT EVO), x86/
# (the NBT) and entrynav2/; OUTPUT receives nbt-manager-$VERSION.nbtr (NBT EVO, with
# the capture shim and the self test's applications, signed with the same key),
# nbt-manager-$VERSION-x86.nbtr and nbt-manager-$VERSION-entrynav2.nbtr (neither:
# docs/original-nbt.md, docs/entrynav2.md). VERSION,
# SEQUENCE and MANAGER_COMPAT come from the environment. Runs only
# tools/package_release.py and tools/bundled_apps.py, never build output; KEY is
# never printed or copied.
set -euo pipefail

key="$1" unsigned="$2" output="$3"
: "${VERSION:?}" "${SEQUENCE:?}" "${MANAGER_COMPAT:?}"
evo="$unsigned/armle-v7"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
mkdir -p "$output"

common=(--key "$key" --version "$VERSION" --sequence "$SEQUENCE" --compat "$MANAGER_COMPAT")
# The bundled applications as packages signed with the same key: named
# components of the release (docs/self-test.md).
mapfile -t bundled < <(python3 tools/bundled_apps.py --programs "$evo/selftest" \
  --version "$VERSION" --sequence "$SEQUENCE" --key "$key" --output "$work/bundled")
(( ${#bundled[@]} == 3 )) || { echo "::error::the bundled applications were not signed"; exit 1; }
# FOLDER PLATFORM SUFFIX WORKER [more options]: one unit's release.
release() {
  local built="$unsigned/$1" platform="$2" suffix="$3" worker="$4"
  shift 4
  python3 tools/package_release.py --platform "$platform" --launcher "$built/nbt-manager-launcher" \
    --gui "$built/nbt-manager-gui" --worker "$built/$worker" --plugin-dir "$built/NbtManager" \
    --component runner="$built/nbt-runner" "$@" \
    --output "$output/nbt-manager-$VERSION$suffix.nbtr" "${common[@]}"
}
release armle-v7 qnx6.5-armv7le "" nbt-managerd-qnx --capture-lib "$evo/libnbt-capture.so" "${bundled[@]}"
release x86 qnx6.5-x86 -x86 nbt-managerd-qnx
release entrynav2 linux3.12-armv7hf -entrynav2 nbt-managerd

# No line of the private key may appear in the output, nor in what went into
# it: a compressed component would hide it.
python3 -I - "$key" "$output" "$unsigned" "$work" <<'EOF'
import os, sys
key = open(sys.argv[1], "rb").read()
lines = [l for l in key.splitlines() if len(l) >= 40 and not l.startswith(b"-----")]
for top in sys.argv[2:]:
    for folder, _, names in os.walk(top):
        for path in (os.path.join(folder, name) for name in names):
            data = open(path, "rb").read()
            if any(l in data for l in lines):
                sys.exit(f"private key material in {path}")
EOF
