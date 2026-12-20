#!/usr/bin/env bash
# SPDX-License-Identifier: MPL-2.0
# Rewrites ci/qnx/files.txt and ci/qnx/car-x86.txt: runs clean QNX builds under
# strace and lists the toolchain files they used, and the original NBT's library
# files its links and checks opened. Run it when a release build needs a header or
# library the image lacks, then rebuild the image (ci/qnx/README.md).
#
#   ci/qnx/trace.sh [APP_DIR...]
#
# Traces this repository's release build for both units (NBT Evo, and with
# QNX_CPU=x86 the original NBT), the SDK's nbt-runner for both (the executable of
# every application released as a bundle: a module or guest appended to it; the SDK
# in NBT_SDK_DIR, default ../sdk) and, for each APP_DIR (an application repository
# such as ../nf-doom, with the SDK next to it), its `make qnx qnx-check`.
# QNX65_TOOLS, QNX_SCREEN_LIBDIR, RHMI_LIBDIR, QNX_SCREEN_LIBDIR_X86 and
# RHMI_LIBDIR_X86 are as for build-image.sh.
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"
root="$(cd "$here/../.." && pwd)"
tools="${QNX65_TOOLS:-$HOME/src/tools/qnx-6.5sp1-tools}"
sdk="${NBT_SDK_DIR:-$root/../sdk}"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
# The host's make: env.sh puts the QNX host tools, GNU make 3.81 among them, first
# on the PATH, and the SDK needs make 4.3 or newer.
make="$(command -v make)"

traced() { # NAME DIR MAKE-ARGS...
  local name="$1" dir="$2"
  shift 2
  (cd "$dir" && strace -f -qq -o "$work/$name.trace" -e trace=%file,%process -s 512 \
     "$make" -j "$(nproc)" "$@" BUILD_DIR="$work/$name" >"$work/$name.log" 2>&1) \
    || { tail -20 "$work/$name.log" >&2; echo "trace: the $name build failed" >&2; exit 1; }
}

# shellcheck source=/dev/null
source "$tools/env.sh"
export QNX_ENV="$tools/env.sh" QNX_SCREEN_LIBDIR="${QNX_SCREEN_LIBDIR:?}" RHMI_LIBDIR="${RHMI_LIBDIR:?}"
x86=(QNX_CPU=x86 QNX_SCREEN_LIBDIR="${QNX_SCREEN_LIBDIR_X86:?}" RHMI_LIBDIR="${RHMI_LIBDIR_X86:?}")
traced manager "$root" qnx qnx-plugin qnx-capture qnx-check \
  APPS_PUBLIC_KEY="$root/release/apps-public.pem" MANAGER_VERSION=trace NBT_SDK_DIR="$sdk"
traced manager-x86 "$root" qnx qnx-plugin qnx-check "${x86[@]}" \
  APPS_PUBLIC_KEY="$root/release/apps-public.pem" MANAGER_VERSION=trace NBT_SDK_DIR="$sdk"
traced nbt-runner "$sdk" nbt-runner
traced nbt-runner-x86 "$sdk" nbt-runner "${x86[@]}"
for app in "$@"; do
  traced "$(basename "$app")" "$app" qnx qnx-check
done
for trace in "$work"/*.trace; do
  python3 -I "$here/trace_files.py" --list "$tools" "$trace"
done | LC_ALL=C sort -u >"$here/files.txt"
# The original NBT's files, by folder: screen/ (QNX_SCREEN_LIBDIR_X86), rhmi/ (RHMI_LIBDIR_X86).
for trace in "$work"/manager-x86.trace "$work"/nbt-runner-x86.trace; do
  python3 -I "$here/trace_files.py" --list "$QNX_SCREEN_LIBDIR_X86" "$trace" | sed 's|^|screen/|'
  python3 -I "$here/trace_files.py" --list "$RHMI_LIBDIR_X86" "$trace" | sed 's|^|rhmi/|'
done | LC_ALL=C sort -u >"$here/car-x86.txt"
echo "ci/qnx/files.txt: $(wc -l <"$here/files.txt") files; ci/qnx/car-x86.txt: $(wc -l <"$here/car-x86.txt") files"
