#!/system/bin/sh
# Use the same BusyBox ash and applets as Magisk's boot scripts, also over ADB.
BB=/data/adb/magisk/busybox
if [ "$1" != --ash ]; then
    export ASH_STANDALONE=1
    exec "$BB" sh "$0" --ash "$@"
fi
shift
MODDIR=/data/adb/modules/oscam_tpm171e
ORIGIN=ctl
. "$MODDIR/common.sh" || exit 1

health() {
    if ! check_health; then
        echo "UNHEALTHY: $HEALTH_ERR"
    elif ! watchdog_alive; then
        echo "UNHEALTHY: supervisor missing"
    elif [ ! -s "$SESSION_FILE" ]; then
        echo "UNHEALTHY: active session missing"
    else
        echo "HEALTHY (hb_age=${AGE}s bridge=$HB_PID watchdog=$WPID power=$(power_state))"
        return 0
    fi
    return 1
}

status() {
    echo "OSCam: $(owned_pids "$OSCAM_BIN" | tr '\n' ' ')"
    echo "Bridge: $(owned_pids "$BRIDGE_BIN")"
    awk '$4=="0A" && $2 ~ /:(2329|22B8)$/ {print "TCP LISTEN", $2}' /proc/net/tcp
    health
}

guard_status() {
    if disabled; then echo "Autostart DISABLED"; else echo "Autostart ENABLED"; fi
    if watchdog_alive; then echo "Watchdog PID $WPID"; else echo "Watchdog stopped"; fi
    [ ! -f "$MANUAL_STOP_FILE" ] || echo "Manual stop until start or reboot"
    echo "Boot attempts: $(cat "$COUNT_FILE" 2>/dev/null || echo 0)"
    echo "Unclean streak: $(cat "$STREAK_FILE" 2>/dev/null || echo 0)"
    [ ! -s "$SESSION_FILE" ] || echo "Session active"
    [ ! -s "$HIST_FILE" ] || tail -n 10 "$HIST_FILE"
    [ ! -s "$GUARD_LOG" ] || tail -n 25 "$GUARD_LOG"
    return 0
}

start_service() {
    local i
    if disabled; then echo "Disabled or pending removal; see guard-status"; return 1; fi
    if [ "$(getprop sys.boot_completed)" != 1 ] || [ -n "$(getprop sys.shutdown.requested)" ]; then
        echo "Android is booting or shutting down"
        return 1
    fi
    if ! watchdog_alive; then
        if daemons_running; then echo "Unsupervised daemons; use restart"; return 1; fi
        rm -f "$MANUAL_STOP_FILE" || return 1
        setsid "$BB" sh "$MODDIR/service.sh" manual </dev/null >/dev/null 2>&1 8>&- &
    fi
    i=0
    while [ "$i" -lt 15 ]; do
        if watchdog_alive && [ -s "$SESSION_FILE" ] && check_health; then
            echo "Supervisor active (PID $WPID). See guard-status for the 60s check."
            return 0
        fi
        sleep 1
        i=$((i+1))
    done
    echo "Not ready within 15s; see guard-status"
    return 1
}

stop_service() {
    local i
    touch "$MANUAL_STOP_FILE" || return 1
    if watchdog_alive; then kill -TERM "$WPID" 2>/dev/null || :; fi
    # Wait until the old supervisor and its shutdown handler are both gone.
    exec 7>"$WATCHDOG_LOCK" || return 1
    i=0
    until flock -n 7; do
        if [ "$i" -ge 15 ]; then echo "Stop still pending"; return 1; fi
        sleep 1
        i=$((i+1))
    done
    if daemons_running; then stop_daemons || return 1; fi
    rm -f "$HB_FILE"
    mark_clean
    exec 7>&-
    echo "Stopped"
}

case "$1" in
    start|stop|restart|guard-reset)
        exec 8>"$CONTROL_LOCK" || exit 1
        flock -n 8 || { echo "Another control operation is running"; exit 1; }
        ;;
esac
case "$1" in
    start) start_service ;;
    stop) stop_service ;;
    restart) stop_service && start_service ;;
    status) status ;;
    health-check) health ;;
    guard-status) guard_status ;;
    guard-reset)
        exec 7>"$WATCHDOG_LOCK" || exit 1
        if ! flock -n 7 || daemons_running || [ -f "$MODDIR/remove" ]; then
            echo "Stop the service first and check for pending removal"
            exit 1
        fi
        rm -f "$MODDIR/disable" "$COUNT_FILE" "$STREAK_FILE" "$HIST_FILE" "$SESSION_FILE" "$CLEAN_FILE" || exit 1
        guard_log "Guard manually reset; ready for start or reboot"
        sync
        guard_status
        ;;
    dump-pids) "$BRIDGE_BIN" --dump-pids ;;
    logs)
        # Old bridge and OSCam logs can include confidential data.
        guard_status
        for f in "$OSCAM_DIR/bridge.log" "$OSCAM_DIR/oscam.log"; do
            [ ! -f "$f" ] || echo "${f##*/}: $(wc -l < "$f") lines"
        done
        ;;
    *) echo "Usage: $0 {start|stop|restart|status|health-check|guard-status|guard-reset|dump-pids|logs}"; exit 1 ;;
esac
