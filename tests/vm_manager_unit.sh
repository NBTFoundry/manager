# SPDX-License-Identifier: MPL-2.0
# Inside the QNX 6.5 VM (ksh; tests/vm_manager_test.sh, make vm-manager-test):
# NBT Manager installed from a signed release as the installer does on a head
# unit, started headless as iDrive's plugin starts it at boot (--door), its
# worker asked over the GUI's channel (vm-manager-probe), then stopped.
# vm-manager.env: KEY_SIZE, RELEASE_SIZE, SHA256, COMPAT (the release),
# SOCKETS (0: the VM cannot start the network stack), QNX_CPU. Every line it
# prints starts with "vm-manager".
B=/proc/boot
. $B/vm-manager.env
say() { echo "vm-manager: $*"; }
fail() {
    say "FAIL $*"
    exit 1
}

# What the unit runs before iDrive: random (/dev/urandom: the worker's ids,
# OpenSSL) and the network stack (local sockets: the launcher's channel to the
# worker; no NIC). The ARM VM's startup describes no CPU caches, which io-pkt
# needs (tests/vm_manager_cache_nop.c), nor a machine name, without which
# uname() fails (the launcher's platform check).
random -t &
if [ "$SOCKETS" != 0 ]; then
    io-pkt-v4 &
fi
uname -m >/dev/null 2>&1 || setconf _CS_MACHINE qemu-virt

# The unit's disks: qnx6, as /fs/sda0 (/opt) and /fs/sda1 (/var/opt), in RAM
# (sync optional: a RAM disk has no flush), /tmp too. Owned by root, group
# root, 0755; the iDrive plugin folders and /var/opt 0775, as on the unit;
# both plugin folders of the original NBT too (docs/original-nbt.md); a
# stock starter.cfg. The ARM VM's block drivers need vm-cache-nop.so.
if [ -f $B/vm-cache-nop.so ]; then
    LD_PRELOAD=$B/vm-cache-nop.so devb-ram ram capacity=131072,nodinit blk cache=2m &
else
    devb-ram ram capacity=131072,nodinit blk cache=2m &
fi
waitfor /dev/hd0 10 || fail "no RAM disk"
mkqnx6fs -q /dev/hd0 || fail "mkqnx6fs"
mount -t qnx6 -o sync=optional /dev/hd0 /fs/unit || fail "qnx6 mount"
U=/fs/unit
mkdir -p $U/opt/hmi/ID5/data/ro $U/opt/hmi/data/ro $U/opt/sys/etc $U/var/opt/hmi/data/rw $U/tmp ||
    fail "unit folders"
chmod -R 0755 $U/opt $U/var
chmod 1777 $U/tmp
chmod 0775 $U/opt/hmi/ID5/data/ro $U/opt/hmi/data/ro $U/var/opt $U/var/opt/hmi/data/rw
cp $B/starter.cfg $U/opt/sys/etc/starter.cfg && chmod 0644 $U/opt/sys/etc/starter.cfg ||
    fail "starter.cfg"
ln -sP $U/opt /opt && ln -sP $U/var /var && ln -sP $U/tmp /tmp || fail "links"
# /dev/urandom gives nothing until random has gathered some entropy (a
# worker started earlier fails); the unit's boot takes far longer than that.
I=0
until read -r X </dev/urandom 2>/dev/null; do
    I=$((I + 1))
    [ $I -le 10 ] || fail "no /dev/urandom"
    sleep 1
done
[ "$SOCKETS" = 0 ] || waitfor /dev/socket 5 || fail "no network stack"
say "unit: $(uname -a)"

# 1. The installer's Install: the launcher uploaded to a private staging
# folder, the manager key and the release on its input, INSTALLED expected
# (standard error apart: the VM's kernel adds its exit lines there).
STAGE=/tmp/nbt-manager-00112233445566778899aabbccddeeff
(umask 077 && mkdir $STAGE && cp $B/nbt-manager-launcher $STAGE/launcher &&
    chmod 700 $STAGE/launcher) || fail "staging"
OUT=$(cat $B/manager-public.pem $B/manager.nbtr |
    $STAGE/launcher --bootstrap-manager $KEY_SIZE $RELEASE_SIZE $COMPAT $SHA256 2>$STAGE.err)
say "install: $OUT"
[ "$OUT" = INSTALLED ] || fail "install refused: $(cat $STAGE.err)"
rm -rf $STAGE $STAGE.err
M=/var/opt/nbt-manager
L=$M/manager/nbt-manager-launcher
[ -x $L ] || fail "no installed launcher"
for P in /opt/hmi/ID5/data/ro /opt/hmi/data/ro /var/opt/hmi/data/rw; do
    [ -f $P/Plugins/NbtManager/libNbtManager.so ] && say "plugin: $P/Plugins/NbtManager"
done
say "plugin status: $($L --plugin-status 2>/dev/null)"
# The installer's Debug log: the launcher, worker and GUI log to it from now.
(umask 077 && : >$M/manager/debug.log) || fail "debug log"

# 2. Headless, as the plugin starts it at boot: the installed launcher's
# --door starts the active slot's worker, verified, and returns once it said
# READY; the worker keeps running (its live record in /dev/shmem).
$L --door || fail "door start"
say "door: started"
sleep 2
[ -f /dev/shmem/nbt-manager.door ] || fail "door: no live record"
DOOR=$(slay -p worker 2>/dev/null)
[ -n "$DOOR" ] || fail "door: worker not running"
say "door: worker $DOOR running"

# 3. The worker asked over its channel, as the GUI does after --open; then
# --open itself (the iDrive menu entry): worker and GUI started. The original
# NBT's GUI runs without a window: past the 10 s that confirm a new release,
# then closed (SIGTERM), the launcher with it. Both need local sockets.
if [ "$SOCKETS" = 0 ]; then
    say "probe: skipped, no local sockets in this VM"
    say "open: skipped, no local sockets in this VM"
else
    vm-manager-probe-qnx $M @touch || fail "touch"
    vm-manager-probe-qnx $M || fail "probe"
    $L --open >/dev/null 2>&1 &
    OPEN=$!
    I=0
    # The child may still be between fork and exec. Looking up its program
    # name here can miss it and skip the timed shutdown altogether.
    while kill -0 "$OPEN" 2>/dev/null; do
        I=$((I + 1))
        [ $I -le 40 ] || fail "open: still running after 40 s"
        [ $I != 15 ] || slay -s TERM gui >/dev/null 2>&1
        sleep 1
    done
    wait $OPEN
    say "open: ended $? after $I s"
    [ "$(slay -p worker 2>/dev/null)" = "$DOOR" ] || fail "open: the door's worker is not alone"
fi

# The original NBT's display probe (docs/original-nbt.md): no NVIDIA libraries
# in the VM, so it says so (status 2).
if [ "$QNX_CPU" = x86 ]; then
    $L --display-probe --window >$M/manager/probe.out 2>&1
    STATUS=$?
    while read -r LINE; do
        say "display probe: $LINE"
    done <$M/manager/probe.out
    say "display probe: exit $STATUS"
fi

# Pairing from the installer (docs/original-nbt.md): the slot's worker started
# as --open starts it; no access point in the VM, so the session says so
# (status 2). The answer verb writes its record.
if [ "$QNX_CPU" = x86 ] && [ "$SOCKETS" != 0 ]; then
    $L --pair-phone wifi --timeout 5 >$M/manager/pair.out 2>&1
    STATUS=$?
    SEEN=
    while read -r LINE; do
        say "pair: $LINE"
        [ "$LINE" != "RESULT UNAVAILABLE network-unavailable" ] || SEEN=1
    done <$M/manager/pair.out
    [ "$STATUS" = 2 ] && [ -n "$SEEN" ] || fail "pair: exit $STATUS"
    $L --pair-phone-answer 0123abcd yes >/dev/null || fail "pair: answer"
    [ -f /dev/shmem/nbt-manager.pair-answer ] || fail "pair: no answer record"
    rm -f /dev/shmem/nbt-manager.pair-answer
fi

# 4. Stopped as at shutdown: SIGTERM, the door ends.
slay -s TERM worker >/dev/null 2>&1
I=0
while [ -n "$(slay -p worker 2>/dev/null)" ]; do
    I=$((I + 1))
    [ $I -le 5 ] || fail "door: still running 5 s after SIGTERM"
    sleep 1
done
say "door: stopped"
BAD=
while read -r LINE; do
    say "log: $LINE"
    case $LINE in
    *"could not be updated"*) BAD=$LINE ;; # the GUI's setup, as a user would see it
    esac
done <$M/manager/debug.log
[ -z "$BAD" ] || fail "setup: $BAD"
say "PASS"
