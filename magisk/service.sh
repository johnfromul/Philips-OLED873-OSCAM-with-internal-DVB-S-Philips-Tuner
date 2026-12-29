#!/system/bin/sh
# Magisk late_start and "ctl.sh start" both run this supervisor in BusyBox ash.
MODDIR=${0%/*}
ORIGIN=service
. "$MODDIR/common.sh" || exit 1
. "$MODDIR/deploy.sh" || exit 1

clean_stop() {
    trap '' TERM INT HUP
    if [ -n "$SLEEP_PID" ]; then
        kill "$SLEEP_PID" 2>/dev/null || :
        wait "$SLEEP_PID" 2>/dev/null || :
        SLEEP_PID=
    fi
    guard_log "Orderly stop ($1)"
    if stop_daemons; then
        mark_clean
        exit 0
    fi
    guard_log "Stop incomplete; preserving session marker"
    rm -f "$WATCHDOG_PID_FILE"
    exit 1
}

check_stop() {
    if [ -f "$MANUAL_STOP_FILE" ] || disabled; then clean_stop requested; fi
    if [ -n "$(getprop sys.shutdown.requested 2>/dev/null)" ]; then clean_stop shutdown; fi
}

# In ash, "sleep N 9>&- &" saves FD 9 on FD 10 for the builtin's lifetime.
# Close it permanently in the child before sleeping. Keep the parent interruptible.
SLEEP_PID=
pause_for() {
    (exec 9>&-; exec /data/adb/magisk/busybox sleep "$1") &
    SLEEP_PID=$!
    wait "$SLEEP_PID"
    SLEEP_PID=
    check_stop
}

fail_start() {
    guard_log "Startup failed ($1); retaining boot_attempts"
    stop_daemons && rm -f "$SESSION_FILE"
    rm -f "$WATCHDOG_PID_FILE"
    sync
    exit 1
}

disabled && exit 0
[ ! -f "$MANUAL_STOP_FILE" ] || exit 0
mkdir -p "$STATE_DIR" || exit 1
# Exactly one supervisor. Do not pass its lock to daemonized children.
exec 9>"$WATCHDOG_LOCK" || exit 1
flock -n 9 || exit 0
trap 'flock -u 9' EXIT
disabled && exit 0
[ ! -f "$MANUAL_STOP_FILE" ] || exit 0
if daemons_running; then
    guard_log "Existing unsupervised processes; use ctl.sh restart"
    exit 1
fi
trap 'clean_stop signal' TERM INT HUP
echo "$$" > "$WATCHDOG_PID_FILE" || exit 1
check_stop

if [ "$1" != manual ]; then
    i=0
    while [ "$(getprop sys.boot_completed)" != 1 ]; do
        [ "$i" -lt 120 ] || fail_start "Android boot timeout"
        pause_for 1
        i=$((i+1))
    done
    pause_for 10
fi

deploy || fail_start "package, install or oscam.conf validation"
check_stop
BOOT_ID=$(cat /proc/sys/kernel/random/boot_id) || fail_start "boot ID"
[ -n "$BOOT_ID" ] || fail_start "empty boot ID"
rm -f "$HB_FILE" "$CLEAN_FILE"
echo "$BOOT_ID $(date +%s)" > "$SESSION_FILE.new" &&
    mv -f "$SESSION_FILE.new" "$SESSION_FILE" || fail_start "session marker"
sync

"$OSCAM_BIN" -b -c "$CONF_DIR" -t "$TMP_DIR" 9>&- || fail_start "OSCam launch"
pause_for 2
"$BRIDGE_BIN" --daemon --host 127.0.0.1 --port 9001 \
    --log "$OSCAM_DIR/bridge.log" --max-log-kb 512 \
    --heartbeat "$HB_FILE" --session-marker "$SESSION_FILE" 9>&- || fail_start "bridge launch"

guard_log "v1.2 ${1:-boot} start; 60s initial observation"
SOAK=1
ASLEEP=0
STRIKES=0
NEXT_CHECK=0
INTERVAL=10
LAST=$(boot_seconds) || fail_start "uptime"
READY=$((LAST+60))

while true; do
    pause_for "$INTERVAL"
    STATE=$(power_state)
    NOW=$(boot_seconds) || continue
    GAP=$((NOW-LAST))
    LAST=$NOW
    if [ "$STATE" = standby ]; then
        if [ "$ASLEEP" = 0 ]; then
            guard_log "Standby; health checks paused"
            ASLEEP=1
        fi
        STRIKES=0
        INTERVAL=30
        continue
    fi
    # Deep suspend may occur entirely between two dumpsys samples.
    if [ "$ASLEEP" = 1 ] || [ "$GAP" -gt $((INTERVAL+15)) ]; then
        NEXT_CHECK=$((NOW+60))
        ASLEEP=0
        STRIKES=0
        guard_log "Wake or sampling gap; 60s grace"
    fi
    if [ "$STATE" = unknown ]; then
        STRIKES=0
        continue
    fi
    [ "$NOW" -ge "$NEXT_CHECK" ] && [ "$NOW" -ge "$READY" ] || continue
    if check_health; then
        if [ "$SOAK" = 1 ]; then
            rm -f "$COUNT_FILE"
            sync
            guard_log "60s soak PASSED; monitoring active"
            INTERVAL=30
            SOAK=0
        elif [ "$STRIKES" -gt 0 ]; then
            guard_log "Health recovered after $STRIKES strike(s)"
        fi
        STRIKES=0
        continue
    fi

    check_stop
    if [ "$SOAK" = 1 ]; then fail_start "60s soak: $HEALTH_ERR"; fi
    STRIKES=$((STRIKES+1))
    guard_log "Health strike $STRIKES/3: $HEALTH_ERR"
    if [ "$STRIKES" -ge 3 ]; then
        guard_log "FAIL-SAFE DISABLE: $HEALTH_ERR"
        touch "$MODDIR/disable" || guard_log "Could not disable module"
        stop_daemons && rm -f "$SESSION_FILE"
        rm -f "$WATCHDOG_PID_FILE"
        sync
        exit 1
    fi
done
