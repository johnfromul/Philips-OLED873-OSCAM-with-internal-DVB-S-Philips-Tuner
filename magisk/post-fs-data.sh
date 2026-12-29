#!/system/bin/sh
# post-fs-data.sh — Fast fail-safe bootloop & delayed-crash guard for oscam_tpm171e (NO sleep!)
# Protects against:
#   1. Immediate bootloop / 60s soak failure (2 consecutive failed boots -> auto-disable)
#   2. Delayed kernel panic / unexpected reboot after hours of uptime
#      (3 unexpected reboots in 24h OR 3 consecutive unclean sessions -> auto-disable)

MODDIR=${0%/*}
ORIGIN=post-fs-data
. "$MODDIR/common.sh" || exit 1
disabled && exit 0
mkdir -p "$STATE_DIR" || exit 1

BOOT_ID=$(cat /proc/sys/kernel/random/boot_id 2>/dev/null)
NOW_EPOCH=$(date +%s 2>/dev/null)
case "$NOW_EPOCH" in ''|*[!0-9]*) NOW_EPOCH=0 ;; esac
COLD_REASON=$(getprop persist.sys.ColdBootReason 2>/dev/null)

# 1. Check immediate bootloop / soak-failure counter
ATTEMPTS=0
if [ -f "$COUNT_FILE" ]; then
    ATTEMPTS=$(cat "$COUNT_FILE" 2>/dev/null)
    valid_number "$ATTEMPTS" || ATTEMPTS=0
fi

if [ "$ATTEMPTS" -ge 2 ]; then
    touch "$MODDIR/disable"
    rm -f "$COUNT_FILE" "$SESSION_FILE"
    guard_log "FAIL-SAFE DISABLE: $ATTEMPTS consecutive boots failed to complete 60s post-start soak (cold_reason=$COLD_REASON)"
    sync
    exit 0
fi

# 2. Check clean shutdown vs unexpected reboot from previous active session
if [ -f "$CLEAN_FILE" ] || [ ! -s "$SESSION_FILE" ]; then
    rm -f "$CLEAN_FILE" "$SESSION_FILE" "$STREAK_FILE"
fi

if [ -f "$SESSION_FILE" ]; then
    read PREV_BOOT PREV_EPOCH < "$SESSION_FILE" 2>/dev/null
    if [ -n "$BOOT_ID" ] && [ -n "$PREV_BOOT" ] && [ "$PREV_BOOT" != "$BOOT_ID" ]; then
        rm -f "$SESSION_FILE"

        STREAK=0
        if [ -f "$STREAK_FILE" ]; then
            STREAK=$(cat "$STREAK_FILE" 2>/dev/null)
            valid_number "$STREAK" || STREAK=0
        fi
        STREAK=$((STREAK + 1))
        echo "$STREAK" > "$STREAK_FILE"

        echo "$NOW_EPOCH $PREV_BOOT ${COLD_REASON:-unknown}" >> "$HIST_FILE"
        # Keep history file bounded (last 20 lines)
        if [ -f "$HIST_FILE" ]; then
            tail -n 20 "$HIST_FILE" > "${HIST_FILE}.tmp" 2>/dev/null && mv -f "${HIST_FILE}.tmp" "$HIST_FILE"
        fi

        # Count unexpected reboots within the last 24 hours (when RTC is valid)
        RECENT_24H=0
        if [ "$NOW_EPOCH" -gt 1600000000 ] && [ -f "$HIST_FILE" ]; then
            CUTOFF=$((NOW_EPOCH - 86400))
            while read EV_EPOCH _REST; do
                case "$EV_EPOCH" in
                    ''|*[!0-9]*) continue ;;
                esac
                if [ "$EV_EPOCH" -ge "$CUTOFF" ] && [ "$EV_EPOCH" -le "$NOW_EPOCH" ]; then
                    RECENT_24H=$((RECENT_24H + 1))
                fi
            done < "$HIST_FILE"
        fi

        guard_log "Detected unexpected reboot during active session (prev_boot=$PREV_BOOT, streak=$STREAK, recent_24h=$RECENT_24H, cold_reason=$COLD_REASON)"

        if [ "$STREAK" -ge 3 ] || [ "$RECENT_24H" -ge 3 ]; then
            touch "$MODDIR/disable"
            rm -f "$COUNT_FILE"
            guard_log "FAIL-SAFE DISABLE: threshold reached (streak=$STREAK, recent_24h=$RECENT_24H) — manual re-enable required via /data/adb/oscam/ctl.sh guard-reset"
            sync
            exit 0
        fi
    fi
fi

# 3. Arm boot_attempts for this boot (cleared after the startup check or an orderly stop)
echo $((ATTEMPTS + 1)) > "$COUNT_FILE.new" && mv -f "$COUNT_FILE.new" "$COUNT_FILE" || {
    touch "$MODDIR/disable"
    guard_log "Cannot persist boot counter; disabling autostart"
}
sync
