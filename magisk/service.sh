#!/system/bin/sh
# service.sh — Starts OSCam + mtal_dvbapi_bridge AFTER clean Android boot,
# clears boot_attempts ONLY after 60s healthy soak, and runs a standby-aware
# fail-safe health monitor (no infinite respawn loops).

MODDIR=${0%/*}
OSCAM_DIR="/data/adb/oscam"
STATE_DIR="$OSCAM_DIR/state"
OSCAM_BIN="$OSCAM_DIR/bin/oscam"
BRIDGE_BIN="$OSCAM_DIR/bin/mtal_dvbapi_bridge"
CONF_DIR="$OSCAM_DIR/conf"
TMP_DIR="$OSCAM_DIR/tmp"

COUNT_FILE="$MODDIR/boot_attempts"
SESSION_FILE="$STATE_DIR/session.active"
CLEAN_FILE="$STATE_DIR/clean_shutdown"
MANUAL_STOP_FILE="$STATE_DIR/manual_stop"
WATCHDOG_PID_FILE="/dev/.oscam_watchdog.pid"
HB_FILE="/dev/.oscam_bridge_hb"
GUARD_LOG="$OSCAM_DIR/guard.log"

mkdir -p "$TMP_DIR" "$STATE_DIR"

guard_log() {
    if [ -f "$GUARD_LOG" ]; then
        SZ=$(wc -c < "$GUARD_LOG" 2>/dev/null)
        case "$SZ" in ''|*[!0-9]*) SZ=0 ;; esac
        if [ "$SZ" -ge 65536 ]; then
            mv -f "$GUARD_LOG" "${GUARD_LOG}.prev" 2>/dev/null
        fi
    fi
    echo "[$(date '+%Y-%m-%d %H:%M:%S' 2>/dev/null)] [service] $*" >> "$GUARD_LOG"
}

get_mono_sec() {
    read _UP _REST < /proc/uptime 2>/dev/null
    echo "${_UP%%.*}"
}

stop_daemons() {
    for p in $(pidof mtal_dvbapi_bridge 2>/dev/null); do kill "$p" 2>/dev/null; done
    for p in $(pidof oscam 2>/dev/null); do kill "$p" 2>/dev/null; done
    sleep 2
    for p in $(pidof mtal_dvbapi_bridge 2>/dev/null); do kill -9 "$p" 2>/dev/null; done
    for p in $(pidof oscam 2>/dev/null); do kill -9 "$p" 2>/dev/null; done
    rm -f "$HB_FILE"
}

on_clean_shutdown() {
    guard_log "Clean shutdown signal received — stopping services and clearing active session marker"
    stop_daemons
    rm -f "$SESSION_FILE" "$WATCHDOG_PID_FILE"
    touch "$CLEAN_FILE"
    sync
    exit 0
}

trap 'on_clean_shutdown' TERM INT HUP

# Check real health of both OSCam and mtal_dvbapi_bridge (not just PID!)
# Sets HEALTH_ERR to empty string if healthy, or reason string if unhealthy.
check_health() {
    HEALTH_ERR=""
    if ! pidof oscam >/dev/null 2>&1; then
        HEALTH_ERR="oscam process not running"
        return 1
    fi
    if ! grep -q ':2329 .* 0A ' /proc/net/tcp 2>/dev/null; then
        HEALTH_ERR="oscam dvbapi port 9001 not listening"
        return 1
    fi
    if ! grep -q ':22B8 .* 0A ' /proc/net/tcp 2>/dev/null; then
        HEALTH_ERR="oscam webif port 8888 not listening"
        return 1
    fi
    if ! pidof mtal_dvbapi_bridge >/dev/null 2>&1; then
        HEALTH_ERR="mtal_dvbapi_bridge process not running"
        return 1
    fi
    if [ ! -f "$HB_FILE" ]; then
        HEALTH_ERR="bridge RAM heartbeat file missing"
        return 1
    fi
    read HB_MONO HB_PID HB_CONN < "$HB_FILE" 2>/dev/null
    case "$HB_MONO" in ''|*[!0-9]*) HEALTH_ERR="bridge heartbeat corrupt"; return 1 ;; esac
    NOW_M=$(get_mono_sec)
    case "$NOW_M" in ''|*[!0-9]*) return 0 ;; esac
    AGE=$((NOW_M - HB_MONO))
    if [ "$AGE" -gt 45 ]; then
        HEALTH_ERR="bridge frozen (heartbeat stale ${AGE}s > 45s)"
        return 1
    fi
    if [ "$HB_CONN" != "1" ]; then
        HEALTH_ERR="bridge disconnected from OSCam dvbapi"
        return 1
    fi
    return 0
}

# Returns:
#   "awake"   — TV screen ON and Awake
#   "standby" — TV asleep / dozing / display OFF
#   "unknown" — dumpsys power unavailable / busy
get_power_state() {
    PWR=$(dumpsys power 2>/dev/null | grep -E 'mWakefulness=|Display Power:' | head -n 4)
    if [ -z "$PWR" ]; then
        echo "unknown"
        return
    fi
    case "$PWR" in
        *mWakefulness=Awake*state=ON*|*state=ON*mWakefulness=Awake*)
            echo "awake"
            ;;
        *mWakefulness=Asleep*|*mWakefulness=Dozing*|*mWakefulness=Dreaming*|*state=OFF*|*state=DOZE*)
            echo "standby"
            ;;
        *)
            echo "unknown"
            ;;
    esac
}

# Abort if module disabled
if [ -f "$MODDIR/disable" ]; then
    exit 0
fi

# 1. Wait for clean Android boot completion (max 120s)
i=0
while [ "$i" -lt 120 ]; do
    if [ "$(getprop sys.boot_completed)" = "1" ]; then
        break
    fi
    sleep 1
    i=$((i + 1))
done

if [ "$(getprop sys.boot_completed)" != "1" ]; then
    guard_log "Android boot did not complete within 120s — aborting service start"
    exit 0
fi

# 2. Let TV services (dtv_svc / playtv) settle
sleep 10
if [ -f "$MODDIR/disable" ]; then
    exit 0
fi

rm -f "$MANUAL_STOP_FILE" "$CLEAN_FILE" "$HB_FILE"
echo "$$" > "$WATCHDOG_PID_FILE"

# Mark active session BEFORE starting daemons (detects delayed crashes on next boot)
BOOT_ID=$(cat /proc/sys/kernel/random/boot_id 2>/dev/null)
NOW_EPOCH=$(date +%s 2>/dev/null)
echo "$BOOT_ID ${NOW_EPOCH:-0}" > "$SESSION_FILE"
sync

# 3. Start daemons once (no respawn loops)
if [ -x "$OSCAM_BIN" ] && ! pidof oscam >/dev/null 2>&1; then
    "$OSCAM_BIN" -b -c "$CONF_DIR" -t "$TMP_DIR"
    sleep 2
fi

if [ -x "$BRIDGE_BIN" ] && ! pidof mtal_dvbapi_bridge >/dev/null 2>&1; then
    "$BRIDGE_BIN" --daemon --host 127.0.0.1 --port 9001 \
        --log "$OSCAM_DIR/bridge.log" --max-log-kb 512 \
        --heartbeat "$HB_FILE" --session-marker "$SESSION_FILE"
fi

guard_log "Daemons started (boot_id=$BOOT_ID) — entering 60s soak window"

# 4. 60s soak window (in 10s slices so clean shutdown signals are handled promptly)
s=0
while [ "$s" -lt 6 ]; do
    sleep 10
    if [ -f "$MANUAL_STOP_FILE" ] || [ -f "$MODDIR/disable" ]; then
        rm -f "$SESSION_FILE" "$WATCHDOG_PID_FILE"
        exit 0
    fi
    s=$((s + 1))
done

if check_health; then
    rm -f "$COUNT_FILE"
    sync
    guard_log "60s post-start soak PASSED — boot_attempts cleared; entering standby-aware monitor"
else
    guard_log "60s post-start soak FAILED ($HEALTH_ERR) — stopping daemons (boot_attempts retained)"
    stop_daemons
    rm -f "$SESSION_FILE" "$WATCHDOG_PID_FILE"
    sync
    exit 0
fi

# 5. Standby-aware health monitor loop (30s interval, fail-safe disable on 3 strikes)
WAS_ASLEEP=0
WAKE_GRACE_UNTIL=0
STRIKES=0

while true; do
    sleep 30

    # Stop monitoring if manually stopped or disabled
    if [ -f "$MANUAL_STOP_FILE" ] || [ -f "$MODDIR/disable" ]; then
        rm -f "$WATCHDOG_PID_FILE"
        exit 0
    fi

    # Check if Android initiated clean shutdown
    SHUTDOWN_REQ=$(getprop sys.shutdown.requested 2>/dev/null)
    if [ -n "$SHUTDOWN_REQ" ]; then
        on_clean_shutdown
    fi

    PSTATE=$(get_power_state)
    NOW_M=$(get_mono_sec)
    case "$NOW_M" in ''|*[!0-9]*) NOW_M=0 ;; esac

    if [ "$PSTATE" = "standby" ]; then
        if [ "$WAS_ASLEEP" -eq 0 ]; then
            WAS_ASLEEP=1
            STRIKES=0
            guard_log "TV entered standby — pausing health checks"
        fi
        continue
    fi

    if [ "$PSTATE" = "unknown" ]; then
        # System busy or dumpsys temporarily unavailable — do not false-alarm
        continue
    fi

    # TV is awake
    if [ "$WAS_ASLEEP" -eq 1 ]; then
        WAS_ASLEEP=0
        STRIKES=0
        WAKE_GRACE_UNTIL=$((NOW_M + 60))
        guard_log "TV woke from standby — 60s grace window before resuming health checks"
        continue
    fi

    if [ "$NOW_M" -lt "$WAKE_GRACE_UNTIL" ]; then
        continue
    fi

    if check_health; then
        if [ "$STRIKES" -gt 0 ]; then
            guard_log "Health recovered after $STRIKES strike(s)"
            STRIKES=0
        fi
    else
        STRIKES=$((STRIKES + 1))
        guard_log "Health check strike $STRIKES/3: $HEALTH_ERR"
        if [ "$STRIKES" -ge 3 ]; then
            guard_log "FAIL-SAFE DISABLE: 3 consecutive health failures ($HEALTH_ERR) — stopping services and disabling autostart"
            stop_daemons
            rm -f "$SESSION_FILE" "$WATCHDOG_PID_FILE"
            touch "$MODDIR/disable"
            sync
            exit 0
        fi
    fi
done
