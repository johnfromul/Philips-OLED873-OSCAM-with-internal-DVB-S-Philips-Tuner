#!/system/bin/sh
# ctl.sh — Control, diagnostics & fail-safe guard helper for /data/adb/oscam

OSCAM_DIR="/data/adb/oscam"
STATE_DIR="$OSCAM_DIR/state"
MODDIR="/data/adb/modules/oscam_tpm171e"
OSCAM_BIN="$OSCAM_DIR/bin/oscam"
BRIDGE_BIN="$OSCAM_DIR/bin/mtal_dvbapi_bridge"
CONF_DIR="$OSCAM_DIR/conf"
TMP_DIR="$OSCAM_DIR/tmp"
HB_FILE="/dev/.oscam_bridge_hb"
WATCHDOG_PID_FILE="/dev/.oscam_watchdog.pid"
SESSION_FILE="$STATE_DIR/session.active"
CLEAN_FILE="$STATE_DIR/clean_shutdown"
MANUAL_STOP_FILE="$STATE_DIR/manual_stop"
STREAK_FILE="$STATE_DIR/unclean_streak"
HIST_FILE="$STATE_DIR/unclean_reboots.log"
GUARD_LOG="$OSCAM_DIR/guard.log"

get_mono_sec() {
    read _UP _REST < /proc/uptime 2>/dev/null
    echo "${_UP%%.*}"
}

case "$1" in
    start)
        mkdir -p "$TMP_DIR" "$STATE_DIR"
        rm -f "$MANUAL_STOP_FILE" "$HB_FILE"
        if ! pidof oscam >/dev/null 2>&1; then
            "$OSCAM_BIN" -b -c "$CONF_DIR" -t "$TMP_DIR"
            sleep 2
        fi
        if ! pidof mtal_dvbapi_bridge >/dev/null 2>&1; then
            "$BRIDGE_BIN" --daemon --host 127.0.0.1 --port 9001 \
                --log "$OSCAM_DIR/bridge.log" --max-log-kb 512 \
                --heartbeat "$HB_FILE"
            sleep 1
        fi
        "$0" status
        ;;
    stop)
        mkdir -p "$STATE_DIR"
        touch "$MANUAL_STOP_FILE"
        if [ -f "$WATCHDOG_PID_FILE" ]; then
            WPID=$(cat "$WATCHDOG_PID_FILE" 2>/dev/null)
            [ -n "$WPID" ] && kill "$WPID" 2>/dev/null || true
            rm -f "$WATCHDOG_PID_FILE"
        fi
        for p in $(pidof mtal_dvbapi_bridge 2>/dev/null); do kill "$p" 2>/dev/null || true; done
        for p in $(pidof oscam 2>/dev/null); do kill "$p" 2>/dev/null || true; done
        sleep 1
        rm -f "$HB_FILE" "$SESSION_FILE"
        touch "$CLEAN_FILE"
        "$0" status
        ;;
    status)
        echo "=== Processes ==="
        ps -A | grep -E 'oscam|mtal_dvbapi' | grep -v grep || echo "  (none running)"
        echo "=== Ports ==="
        netstat -tln 2>/dev/null | grep -E '8888|9001' || echo "  (ports 8888/9001 closed)"
        echo "=== Bridge RAM Heartbeat ==="
        if [ -f "$HB_FILE" ]; then
            read HB_MONO HB_PID HB_CONN < "$HB_FILE" 2>/dev/null
            NOW_M=$(get_mono_sec)
            AGE=$((NOW_M - HB_MONO))
            echo "  pid=$HB_PID connected=$HB_CONN age=${AGE}s (mono=$HB_MONO)"
        else
            echo "  (no heartbeat file)"
        fi
        ;;
    health-check)
        ERR=""
        pidof oscam >/dev/null 2>&1 || ERR="oscam not running"
        [ -z "$ERR" ] && { grep -q ':2329 .* 0A ' /proc/net/tcp 2>/dev/null || ERR="port 9001 not listening"; }
        [ -z "$ERR" ] && { grep -q ':22B8 .* 0A ' /proc/net/tcp 2>/dev/null || ERR="port 8888 not listening"; }
        [ -z "$ERR" ] && { pidof mtal_dvbapi_bridge >/dev/null 2>&1 || ERR="mtal_dvbapi_bridge not running"; }
        if [ -z "$ERR" ]; then
            if [ ! -f "$HB_FILE" ]; then
                ERR="heartbeat missing"
            else
                read HB_MONO HB_PID HB_CONN < "$HB_FILE" 2>/dev/null
                NOW_M=$(get_mono_sec)
                AGE=$((NOW_M - HB_MONO))
                if [ "$AGE" -gt 45 ]; then
                    ERR="bridge heartbeat stale (${AGE}s)"
                elif [ "$HB_CONN" != "1" ]; then
                    ERR="bridge disconnected from OSCam"
                fi
            fi
        fi
        PWR=$(dumpsys power 2>/dev/null | grep -E 'mWakefulness=|Display Power:' | head -n 2 | tr '\n' ' ')
        if [ -z "$ERR" ]; then
            echo "HEALTHY (hb_age=${AGE}s, power: $PWR)"
            exit 0
        else
            echo "UNHEALTHY: $ERR (power: $PWR)"
            exit 1
        fi
        ;;
    guard-status)
        echo "=== Magisk Autostart Module ==="
        if [ -d "$MODDIR" ]; then
            if [ -f "$MODDIR/disable" ]; then
                echo "  installed: YES | state: DISABLED (fail-safe or manual)"
            else
                echo "  installed: YES | state: ENABLED"
            fi
            echo "  boot_attempts: $(cat "$MODDIR/boot_attempts" 2>/dev/null || echo 0)"
        else
            echo "  installed: NO (manual mode)"
        fi
        echo "=== Crash / Session Guard State ==="
        echo "  session.active : $(cat "$SESSION_FILE" 2>/dev/null || echo '(none)')"
        echo "  unclean_streak : $(cat "$STREAK_FILE" 2>/dev/null || echo 0)"
        echo "  watchdog_pid   : $(cat "$WATCHDOG_PID_FILE" 2>/dev/null || echo '(none)')"
        echo "=== Recent Unclean Reboots ==="
        tail -n 10 "$HIST_FILE" 2>/dev/null || echo "  (none)"
        echo "=== guard.log (tail 25) ==="
        tail -n 25 "$GUARD_LOG" 2>/dev/null || echo "  (no guard.log)"
        ;;
    guard-reset)
        rm -f "$MODDIR/disable" "$MODDIR/boot_attempts" "$SESSION_FILE" "$MANUAL_STOP_FILE" "$STREAK_FILE" "$HIST_FILE" 2>/dev/null
        echo "[$(date '+%Y-%m-%d %H:%M:%S' 2>/dev/null)] [ctl] Manual guard-reset executed — autostart re-enabled" >> "$GUARD_LOG"
        sync
        echo "Guard counters cleared and module re-enabled (if installed)."
        "$0" guard-status
        ;;
    dump-pids)
        "$BRIDGE_BIN" --dump-pids
        ;;
    logs)
        echo "=== bridge.log (tail 25) ==="
        tail -n 25 "$OSCAM_DIR/bridge.log" 2>/dev/null || echo "  (no bridge.log)"
        echo "=== oscam.log (tail 25) ==="
        tail -n 25 "$OSCAM_DIR/oscam.log" 2>/dev/null || echo "  (no oscam.log)"
        ;;
    *)
        echo "Usage: $0 {start|stop|status|health-check|guard-status|guard-reset|dump-pids|logs}"
        exit 1
        ;;
esac
