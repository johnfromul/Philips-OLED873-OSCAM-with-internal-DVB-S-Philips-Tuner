# Shared by Magisk BusyBox ash and ctl.sh. Caller supplies MODDIR.
umask 077
OSCAM_DIR=/data/adb/oscam
STATE_DIR="$OSCAM_DIR/state"
CONF_DIR="$OSCAM_DIR/conf"
TMP_DIR="$OSCAM_DIR/tmp"
OSCAM_BIN="$OSCAM_DIR/bin/oscam"
BRIDGE_BIN="$OSCAM_DIR/bin/mtal_dvbapi_bridge"
COUNT_FILE="$MODDIR/boot_attempts"
SESSION_FILE="$STATE_DIR/session.active"
CLEAN_FILE="$STATE_DIR/clean_shutdown"
STREAK_FILE="$STATE_DIR/unclean_streak"
HIST_FILE="$STATE_DIR/unclean_reboots.log"
GUARD_LOG="$OSCAM_DIR/guard.log"
HB_FILE=/dev/.oscam_bridge_hb
WATCHDOG_PID_FILE=/dev/.oscam_watchdog.pid
WATCHDOG_LOCK=/dev/.oscam_watchdog.lock
CONTROL_LOCK=/dev/.oscam_ctl.lock
# A manual stop applies until start or the next boot. Never erase it on late start.
MANUAL_STOP_FILE=/dev/.oscam_manual_stop

guard_log() {
    local size
    if [ -f "$GUARD_LOG" ]; then
        size=$(wc -c < "$GUARD_LOG" 2>/dev/null)
        if [ "${size:-0}" -ge 65536 ] 2>/dev/null; then
            mv -f "$GUARD_LOG" "$GUARD_LOG.prev" || return 1
        fi
    fi
    echo "[$(date '+%Y-%m-%d %H:%M:%S')] [$ORIGIN] $*" >> "$GUARD_LOG"
}

disabled() {
    [ -f "$MODDIR/disable" ] || [ -f "$MODDIR/remove" ]
}

# Decimal only. Avoid feeding shell arithmetic arbitrary or octal strings.
valid_number() {
    case "$1" in ''|*[!0-9]*|0?*) return 1 ;; esac
    [ "${#1}" -le 10 ] && [ "$1" -le 2147483647 ] 2>/dev/null
}

boot_seconds() {
    local up rest
    read -r up rest < /proc/uptime || return 1
    up=${up%%.*}
    valid_number "$up" && echo "$up"
}

# Do not signal a different OSCam installation or a recycled PID.
owned_pids() {
    local exe p
    exe=$1
    for p in $(pidof "${exe##*/}" 2>/dev/null); do
        valid_number "$p" && [ "$p" -gt 1 ] || continue
        [ "$(readlink "/proc/$p/exe" 2>/dev/null)" = "$exe" ] && echo "$p"
    done
}

watchdog_alive() {
    [ -f "$WATCHDOG_PID_FILE" ] && read -r WPID < "$WATCHDOG_PID_FILE" || return 1
    valid_number "$WPID" && [ "$WPID" -gt 1 ] &&
        [ "$(readlink "/proc/$WPID/fd/9" 2>/dev/null)" = "$WATCHDOG_LOCK" ]
}

signal_owned() {
    local p
    for p in $(owned_pids "$BRIDGE_BIN") $(owned_pids "$OSCAM_BIN"); do
        kill "-$1" "$p" 2>/dev/null || :
    done
}

daemons_running() {
    [ -n "$(owned_pids "$OSCAM_BIN")$(owned_pids "$BRIDGE_BIN")" ]
}

stop_daemons() {
    local tries
    signal_owned TERM
    tries=0
    while daemons_running && [ "$tries" -lt 3 ]; do
        sleep 1
        tries=$((tries+1))
    done
    if daemons_running; then
        signal_owned KILL
        sleep 1
        daemons_running && return 1
    fi
    rm -f "$HB_FILE" "$HB_FILE.tmp"
}

mark_clean() {
    rm -f "$SESSION_FILE" "$WATCHDOG_PID_FILE" "$COUNT_FILE"
    touch "$CLEAN_FILE"
    sync
}

power_state() {
    local state
    state=$(timeout -k 1 4 dumpsys power 2>/dev/null | grep -E 'mWakefulness=|Display Power:' | head -n 4)
    case "$state" in
        *mWakefulness=Asleep*|*mWakefulness=Dozing*|*mWakefulness=Dreaming*|*state=OFF*|*state=DOZE*) echo standby ;;
        *mWakefulness=Awake*state=ON*|*state=ON*mWakefulness=Awake*) echo awake ;;
        *) echo unknown ;;
    esac
}

# State 0A = LISTEN. Only the local address (column 2) is relevant.
check_ports() {
    local result
    result=$(awk '
        $4 == "0A" && $2 ~ /:2329$/ {
            if ($2 == "0100007F:2329") local9001=1
            else external=1
        }
        $4 == "0A" && $2 ~ /:22B8$/ { web=1 }
        END {
            if (external) print "port 9001 outside IPv4 loopback"
            else if (!local9001) print "127.0.0.1:9001 not listening"
            else if (!web) print "WebIf 8888 not listening"
        }
    ' /proc/net/tcp) || result="cannot read TCP state"
    if [ -r /proc/net/tcp6 ] && grep -qE '^[[:space:]]*[0-9]+: [[:xdigit:]]+:2329 [^ ]+ 0A ' /proc/net/tcp6; then
        result="port 9001 outside IPv4 loopback"
    fi
    [ -z "$result" ] && return 0
    HEALTH_ERR=$result
    return 1
}

check_health() {
    local now stamp extra
    HEALTH_ERR= AGE= HB_PID= HB_CONN=
    if [ -z "$(owned_pids "$OSCAM_BIN")" ]; then
        HEALTH_ERR="OSCam not running"
    elif ! check_ports; then
        return 1
    elif [ ! -f "$HB_FILE" ]; then
        HEALTH_ERR="heartbeat missing"
    elif ! read -r stamp HB_PID HB_CONN extra < "$HB_FILE" ||
         ! valid_number "$stamp" || ! valid_number "$HB_PID" ||
         [ -n "$extra" ] || [ "$HB_PID" -le 1 ]; then
        HEALTH_ERR="heartbeat corrupt"
    elif [ "$(owned_pids "$BRIDGE_BIN")" != "$HB_PID" ]; then
        HEALTH_ERR="bridge PID mismatch or missing"
    elif ! now=$(boot_seconds); then
        HEALTH_ERR="uptime unavailable"
    else
        AGE=$((now-stamp))
        if [ "$AGE" -lt 0 ] || [ "$AGE" -gt 45 ]; then
            HEALTH_ERR="heartbeat age out of range (${AGE}s)"
        elif [ "$HB_CONN" != 1 ]; then
            HEALTH_ERR="bridge disconnected"
        fi
    fi
    [ -z "$HEALTH_ERR" ]
}
