#!/usr/bin/env bash
# SPDX-License-Identifier: MPL-2.0
# Builds the private QNX build image of the release workflow, and with --push
# publishes it to ghcr.io and prints the digest to pin in
# .github/workflows/build-qnx.yml. Its context holds only the files listed in
# ci/qnx/files.txt, from a local QNX 6.5 SP1 toolchain, four NBT Evo libraries
# and the original NBT's libraries ci/qnx/car-x86.txt names; none of them is ever
# committed. See ci/qnx/README.md.
#
#   ci/qnx/build-image.sh [--push]
#
# QNX65_TOOLS (default ~/src/tools/qnx-6.5sp1-tools), QNX_SCREEN_LIBDIR (libscreen.so,
# libcrypto.so) and RHMI_LIBDIR (libAppFramework.A.so, libCoreFramework.A.so) name
# the inputs, QNX_SCREEN_LIBDIR_X86 and RHMI_LIBDIR_X86 the original NBT's (its
# system and framework libraries). NBT_QNX_IMAGE overrides the image name.
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"
tools="${QNX65_TOOLS:-$HOME/src/tools/qnx-6.5sp1-tools}"
image="${NBT_QNX_IMAGE:-ghcr.io/nbtfoundry/qnx65-build}"
push=0
[[ "${1:-}" == "--push" ]] && push=1

fail() { echo "build-image: $*" >&2; exit 1; }
[[ -x "$tools/sdk/host/linux/x86/usr/bin/qcc" ]] || fail "no QNX 6.5 SP1 toolchain at $tools (set QNX65_TOOLS)"
for f in libscreen.so libcrypto.so; do
  [[ -f "${QNX_SCREEN_LIBDIR:?set QNX_SCREEN_LIBDIR}/$f" ]] || fail "missing $f in QNX_SCREEN_LIBDIR"
done
for f in libAppFramework.A.so libCoreFramework.A.so; do
  [[ -f "${RHMI_LIBDIR:?set RHMI_LIBDIR}/$f" ]] || fail "missing $f in RHMI_LIBDIR"
done
# The original NBT's: car-x86.txt's screen/ lines from QNX_SCREEN_LIBDIR_X86, rhmi/ from RHMI_LIBDIR_X86.
x86_files() { sed -n "s|^$1/||p" "$here/car-x86.txt"; }
for f in $(x86_files screen); do
  [[ -e "${QNX_SCREEN_LIBDIR_X86:?set QNX_SCREEN_LIBDIR_X86}/$f" ]] || fail "missing $f in QNX_SCREEN_LIBDIR_X86"
done
for f in $(x86_files rhmi); do
  [[ -e "${RHMI_LIBDIR_X86:?set RHMI_LIBDIR_X86}/$f" ]] || fail "missing $f in RHMI_LIBDIR_X86"
done

context="$(mktemp -d)"
trap 'rm -rf "$context"' EXIT
mkdir -p "$context/qnx" "$context/car/screen" "$context/car/rhmi" "$context/car/x86/screen" "$context/car/x86/rhmi"
# tar keeps the toolchain's symlinks (files.txt lists their targets too).
tar -C "$tools" -cf - -T "$here/files.txt" | tar -C "$context/qnx" -xf -
cp -L "$QNX_SCREEN_LIBDIR"/{libscreen.so,libcrypto.so} "$context/car/screen/"
cp -L "$RHMI_LIBDIR"/{libAppFramework.A.so,libCoreFramework.A.so} "$context/car/rhmi/"
x86_files screen | tar -C "$QNX_SCREEN_LIBDIR_X86" -cf - -T - | tar -C "$context/car/x86/screen" -xf -
x86_files rhmi | tar -C "$RHMI_LIBDIR_X86" -cf - -T - | tar -C "$context/car/x86/rhmi" -xf -
cp "$here/Dockerfile" "$context/"

# The tag names the content: the Dockerfile and every input file.
tag="$( (cd "$context" && find . -type f -print0 | sort -z | xargs -0 sha256sum) | sha256sum | cut -c1-12)"
docker build --pull=false -t "$image:$tag" "$context" >&2
echo "built $image:$tag ($(du -sh "$context" | cut -f1) of inputs)" >&2
if (( push )); then
  docker push -q "$image:$tag" >&2
  docker image inspect "$image:$tag" --format '{{index .RepoDigests 0}}'
fi
