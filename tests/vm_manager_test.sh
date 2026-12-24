#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
# make vm-manager-test: NBT Manager in the SDK's QNX 6.5 VM (QNX_CPU armle-v7,
# NBT Evo, or x86, the original NBT). A release signed as the kits sign it
# (tools/package_release.py: launcher, GUI, worker, iDrive plugin, capture
# shim, runner) is installed by the launcher's --bootstrap-manager, as the
# installer does on a head unit, then started headless and asked over its
# channel (tests/vm_manager_unit.sh runs inside, tests/vm_manager_probe.cpp).
#
# From the Makefile: BUILD_DIR (the QNX build), NBT_SDK_DIR, QNX_CPU,
# QNX_TARGET. Optional: NBT_KEYS_DIR (the kits' manager key pair,
# manager-private.pem and manager-public.pem; without them a throwaway pair),
# VM_MANAGER_RELEASE_ARGS (more package_release.py options, e.g.
# "--compress zstd"), QEMU_RUN_SECS, QEMU_KEEP_LOG (run.sh).
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
B=$BUILD_DIR
T=$QNX_TARGET/$QNX_CPU
# The release and the VM's other inputs, rebuilt each run (build output).
W=$B/vm-manager
rm -rf "$W"
mkdir -p "$W"

KEYS=${NBT_KEYS_DIR:-$HOME/.local/share/nbt-manager/keys}
if [ -f "$KEYS/manager-private.pem" ] && [ -f "$KEYS/manager-public.pem" ]; then
    KEY=$KEYS/manager-private.pem
    cp "$KEYS/manager-public.pem" "$W/manager-public.pem"
else
    KEY=$W/manager-private.pem
    (umask 077 && openssl genpkey -algorithm RSA -pkeyopt rsa_keygen_bits:3072 -out "$KEY" 2>/dev/null)
    openssl pkey -in "$KEY" -pubout -out "$W/manager-public.pem"
fi

# The platform the release names, once the packager takes it (x86: required).
PLATFORM=
if python3 "$ROOT/tools/package_release.py" --help | grep -q -- --platform; then
    case "$QNX_CPU" in
        x86) PLATFORM="--platform qnx6.5-x86" ;;
        *) PLATFORM="--platform qnx6.5-armv7le" ;;
    esac
fi
COMPAT=nbt-vm-test
SEQUENCE=1
# The capture shim hooks Evo's iDrive: the original NBT's release carries none (build_release.py).
CAPTURE="--capture-lib $B/libnbt-capture.so"
[ "$QNX_CPU" != x86 ] || CAPTURE=
# shellcheck disable=SC2086 # option lists
python3 "$ROOT/tools/package_release.py" --launcher "$B/nbt-manager-launcher" \
    --gui "$B/nbt-manager-gui" --worker "$B/nbt-managerd-qnx" --plugin-dir "$B/NbtManager" \
    $CAPTURE --component "runner=$B/nbt-runner" \
    --key "$KEY" --output "$W/manager.nbtr" --version vm-test --sequence "$SEQUENCE" \
    --compat "$COMPAT" $PLATFORM ${VM_MANAGER_RELEASE_ARGS:-}
SHA256=$(sha256sum "$W/manager.nbtr" | cut -d' ' -f1)

# What differs between the two VMs (tests/vm_manager_unit.sh): the ARM one
# runs no network stack (io-pkt needs the CPU caches its startup does not
# describe), so neither the worker's channel nor --open is tried there, and
# starts its block drivers with vm-cache-nop.so.
if [ "$QNX_CPU" = x86 ]; then
    SOCKETS=1 VM=
    set -- -x "vm-manager-probe: slot 0 verified, sequence $SEQUENCE, release $SHA256\$" \
        -x 'vm-manager-probe: STATUS -> STATUS 0 ' -x 'vm-manager-probe: LIST -> APPS 0$' \
        -x 'vm-manager-probe: touch ok' \
        -x 'vm-manager-probe: worker exited with status 0' -x 'vm-manager-probe: PASS' \
        -x 'vm-manager: open: ended 0 after 1[5-9] s$' \
        -x 'vm-manager: log: .* launcher\[[0-9]+\] GUI started' \
        -x 'vm-manager: log: .* launcher\[[0-9]+\] GUI ready after' \
        -x 'vm-manager: log: .* gui\[[0-9]+\] car screen: no window: no WAL server' \
        -x "vm-manager: log: .* no window: this unit's screen \\(qnx6.5-x86\\) is not used" \
        -x 'vm-manager: log: .* launcher\[[0-9]+\] GUI closed$' \
        -x 'vm-manager: log: .* launcher\[[0-9]+\] manager closed' \
        -x 'vm-manager: display probe: RESULT UNAVAILABLE /lib/libKD.so absent' \
        -x 'vm-manager: display probe: exit 2$'
else
    SOCKETS=0 VM=$B/vm-cache-nop.so
    set -- -x 'vm-manager: probe: skipped' -x 'vm-manager: open: skipped'
fi
{
    echo "KEY_SIZE=$(wc -c < "$W/manager-public.pem" | tr -d ' ')"
    echo "RELEASE_SIZE=$(wc -c < "$W/manager.nbtr" | tr -d ' ')"
    echo "SHA256=$SHA256"
    echo "COMPAT=$COMPAT"
    echo "SOCKETS=$SOCKETS"
    echo "QNX_CPU=$QNX_CPU"
} > "$W/vm-manager.env"
# A stock starter.cfg (the capture shim's tests' copy), where the unit has it.
cp "$ROOT/tests/corpus/starter-config/stock.cfg" "$W/starter.cfg"
echo "vm-manager-test: $QNX_CPU release $SHA256" >&2

# shellcheck disable=SC2086 # $VM: none or one file
QEMU_RUN_SECS=${QEMU_RUN_SECS:-120} "$NBT_SDK_DIR/tools/qnx65-vm/run.sh" \
    -c "pipe &" -c "waitfor /dev/pipe 4" -c "ksh /proc/boot/vm_manager_unit.sh" \
    -x 'vm-manager: install: INSTALLED$' -x 'vm-manager: plugin: /' \
    -x 'vm-manager: plugin status: PLUGIN no-idrive' -x 'vm-manager: door: worker [0-9]+ running' \
    -x 'vm-manager: door: stopped' -x 'vm-manager: PASS' "$@" \
    "$ROOT/tests/vm_manager_unit.sh" "$W/vm-manager.env" "$W/manager-public.pem" \
    "$W/manager.nbtr" "$W/starter.cfg" "$B/nbt-manager-launcher" "$B/vm-manager-probe-qnx" \
    "$T/sbin/pipe" "$T/bin/ksh" "$T/bin/waitfor" "$T/bin/cat" "$T/bin/cp" "$T/bin/mkdir" \
    "$T/bin/chmod" "$T/bin/ln" "$T/bin/rm" "$T/bin/uname" "$T/usr/bin/setconf" \
    "$T/usr/bin/sleep" "$T/bin/mount" "$T/usr/sbin/random" "$T/sbin/io-pkt-v4" \
    "$T/sbin/devb-ram" "$T/sbin/mkqnx6fs" "$T/lib/dll/io-blk.so" "$T/lib/dll/cam-disk.so" \
    "$T/lib/dll/fs-qnx6.so" "$T/lib/libcam.so.2" "$T/usr/lib/libcrypto.so.1" \
    "$T/usr/lib/libcrypto.so.2" "$T/usr/lib/libz.so.2" $VM
