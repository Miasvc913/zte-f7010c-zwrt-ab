#!/bin/sh
# host_boot.sh - Executed in stock 4.19 init_pid_ns to kexec into ZWRT Slot A or B
# Safety:
#   - Never formats or modifies mtd0..mtd10 / mtd12 / ubi0_0
#   - Validates 4-volume layout & SHA-256 of Image + board.dtb + rootfs.squashfs before kexec
#   - Implements A/B trial + fallback; if both fail, cleanly stays in stock 4.19
#   - Arms 60s hardware WDT (timeout=60, feeddog=disable) right before kexec
trap "" HUP INT
set -u

LOCK="/var/run/zwrt_host_boot.lock"
[ -f "$LOCK" ] && exit 0
touch "$LOCK"

DATA_MNT="/tmp/zwrt_data"
SLOT_MNT="/tmp/zwrt_slot"
STATE_FILE="$DATA_MNT/ab/state.env"
KEXEC_BIN="$DATA_MNT/ab/mini_kexec"

cleanup() {
    umount "$SLOT_MNT" 2>/dev/null || true
    umount "$DATA_MNT" 2>/dev/null || true
}

# Require all 4 UBI volumes present (stock 4.19 static /dev lacks /dev/ubi0_* nodes)
if [ ! -d /sys/class/ubi/ubi0_0 ] || [ ! -d /sys/class/ubi/ubi0_1 ] || [ ! -d /sys/class/ubi/ubi0_2 ] || [ ! -d /sys/class/ubi/ubi0_3 ]; then
    echo "[zwrt-boot] 4-volume UBI layout not present; staying in stock 4.19"
    exit 0
fi

mkdir -p "$DATA_MNT" "$SLOT_MNT"
if ! mount -t ubifs ubi0_3 "$DATA_MNT"; then
    echo "[zwrt-boot] Failed to mount ubi0_3; staying in stock 4.19"
    exit 0
fi

# Emergency manual bypass file: touch /opt/upt/apps/ZWRT_DISABLE to stay in stock 4.19
if [ -f /opt/upt/apps/ZWRT_DISABLE ] || [ -f "$DATA_MNT/ab/DISABLE" ]; then
    echo "[zwrt-boot] Bypass flag present; staying in stock 4.19"
    cleanup
    exit 0
fi

if [ ! -x "$KEXEC_BIN" ] || [ ! -f "$STATE_FILE" ]; then
    echo "[zwrt-boot] Missing mini_kexec or state.env; staying in stock 4.19"
    cleanup
    exit 0
fi

ACTIVE="a"
CONFIRMED="a"
TRY_SLOT=""
TRY_A_FAILED=0
TRY_B_FAILED=0
. "$STATE_FILE"

# Decide candidate slot order
CANDIDATE=""
if [ -n "$TRY_SLOT" ]; then
    if [ "$TRY_SLOT" = "a" ] && [ "$TRY_A_FAILED" -eq 0 ]; then
        CANDIDATE="a"
        TRY_A_FAILED=1
    elif [ "$TRY_SLOT" = "b" ] && [ "$TRY_B_FAILED" -eq 0 ]; then
        CANDIDATE="b"
        TRY_B_FAILED=1
    fi
fi

if [ -z "$CANDIDATE" ]; then
    # Try ACTIVE (confirmed) slot if not yet failed
    if [ "$ACTIVE" = "a" ] && [ "$TRY_A_FAILED" -eq 0 ]; then
        CANDIDATE="a"
        TRY_A_FAILED=1
    elif [ "$ACTIVE" = "b" ] && [ "$TRY_B_FAILED" -eq 0 ]; then
        CANDIDATE="b"
        TRY_B_FAILED=1
    elif [ "$ACTIVE" = "a" ] && [ "$TRY_B_FAILED" -eq 0 ]; then
        CANDIDATE="b"
        TRY_B_FAILED=1
    elif [ "$ACTIVE" = "b" ] && [ "$TRY_A_FAILED" -eq 0 ]; then
        CANDIDATE="a"
        TRY_A_FAILED=1
    fi
fi

if [ -z "$CANDIDATE" ]; then
    echo "[zwrt-boot] Both A and B slots exhausted; staying safely in stock 4.19!"
    cleanup
    exit 0
fi

if [ "$CANDIDATE" = "a" ]; then
    VOL="ubi0_1"
else
    VOL="ubi0_2"
fi

echo "[zwrt-boot] Selected slot=$CANDIDATE ($VOL)"
if ! mount -t ubifs -o ro "$VOL" "$SLOT_MNT"; then
    echo "[zwrt-boot] Failed to mount $VOL; staying in stock 4.19"
    cleanup
    exit 0
fi

if [ ! -s "$SLOT_MNT/Image" ] || [ ! -s "$SLOT_MNT/board.dtb" ] || [ ! -s "$SLOT_MNT/SHA256SUMS" ]; then
    echo "[zwrt-boot] Slot $CANDIDATE incomplete; staying in stock 4.19"
    cleanup
    exit 0
fi

echo "[zwrt-boot] Verifying slot $CANDIDATE SHA-256..."
if ! (cd "$SLOT_MNT" && sha256sum -c SHA256SUMS); then
    echo "[zwrt-boot] Slot $CANDIDATE SHA-256 MISMATCH! Staying in stock 4.19"
    cleanup
    exit 0
fi

# Copy Image, board.dtb, mini_kexec to RAM (/tmp) before unmounting flash
cp "$KEXEC_BIN" /tmp/mini_kexec
chmod +x /tmp/mini_kexec
cp "$SLOT_MNT/Image" /tmp/zwrt_Image
cp "$SLOT_MNT/board.dtb" /tmp/zwrt_board.dtb

# Atomically record attempt BEFORE kexec so a crash/WDT reset advances the fallback state
TMP_STATE="$DATA_MNT/ab/.state.env.tmp"
cat > "$TMP_STATE" <<EOF
ACTIVE=$ACTIVE
CONFIRMED=$CONFIRMED
TRY_SLOT=$TRY_SLOT
TRY_A_FAILED=$TRY_A_FAILED
TRY_B_FAILED=$TRY_B_FAILED
EOF
sync
mv -f "$TMP_STATE" "$STATE_FILE"
sync

# Load into kexec while flash is still clean
if ! /tmp/mini_kexec --load /tmp/zwrt_Image /tmp/zwrt_board.dtb; then
    echo "[zwrt-boot] mini_kexec --load failed! Staying in stock 4.19"
    cleanup
    exit 0
fi

# Unmount our temporary mounts cleanly
cleanup
sync

# Remount all 5 writable stock mounts read-only (proven safe in Stage 1.3 / 2.1A / 2.1B)
for mp in /opt/upt/apps /userconfig /tagparam /wlan /usr/local/ct; do
    mount -o remount,ro "$mp" 2>/dev/null || true
done
sync

# Bring down stock network interfaces (NEVER rmmod switch.ko!)
for dev in pon0 pon sw omci oam idm0 idm1 br0 eth0 eth1 eth2 eth3; do
    ifconfig "$dev" down 2>/dev/null || true
done

# Arm 60-second hardware WDT hard-reset fallback (proven at 59.75s!)
echo "timeout=60" > /proc/watchdog/ctrl
echo "feeddog=disable" > /proc/watchdog/ctrl

echo "[zwrt-boot] Executing kexec into ZWRT slot=$CANDIDATE (60s HW WDT armed)..."
exec /tmp/mini_kexec --exec
