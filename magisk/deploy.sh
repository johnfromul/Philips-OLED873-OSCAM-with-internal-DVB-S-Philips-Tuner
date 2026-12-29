# Called with the supervisor lock held, before any daemon starts.
install_runtime_file() {
    local src dst mode
    src=$1
    dst=$2
    mode=$3
    [ ! -L "$dst" ] && [ ! -d "$dst" ] || return 1
    if ! cmp -s "$src" "$dst" 2>/dev/null; then
        cp "$src" "$dst.new" && chmod "$mode" "$dst.new" &&
            cmp -s "$src" "$dst.new" && mv -f "$dst.new" "$dst" || return 1
    fi
    [ -x "$dst" ] || chmod "$mode" "$dst"
}

# Patch ONLY the [dvbapi] section. Preserve separate global, reader and WebIf settings.
# Status 3 means no change. Never back up a migrated config over the original.
migrate_bind() {
    local config backup temporary rc
    config="$CONF_DIR/oscam.conf"
    backup="$STATE_DIR/oscam.conf.pre-v1.2"
    [ -f "$config" ] && [ ! -L "$config" ] || return 1
    temporary=$(mktemp "$CONF_DIR/.bind.XXXXXX") || return 1
    awk '
        { line=$0; sub(/^[[:space:]]+/, "", line); sub(/[[:space:]]+$/, "", line) }
        line ~ /^\[.*\]$/ {
            dvb=(line=="[dvbapi]")
            if (dvb) {
                sections++
                cr=($0 ~ /\r$/ ? "\r" : "")
                header=NR
            }
        }
        dvb && tolower(line) ~ /^serverip[[:space:]]*=/ {
            entries++
            if (tolower(line) !~ /^serverip[[:space:]]*=[[:space:]]*127\.0\.0\.1$/) changed=1
            next
        }
        { lines[NR]=$0 }
        END {
            if (sections!=1) exit 2
            if (entries==1 && !changed) exit 3
            for (i=1; i<=NR; ++i) {
                if (i in lines) print lines[i]
                if (i==header) print "serverip                      = 127.0.0.1" cr
            }
        }
    ' "$config" > "$temporary"
    rc=$?
    if [ "$rc" = 3 ]; then
        rm -f "$temporary"
        return 0
    fi
    if [ "$rc" != 0 ] || [ ! -s "$temporary" ]; then
        rm -f "$temporary"
        return 1
    fi
    if [ ! -f "$backup" ]; then
        cp "$config" "$backup.new" && chmod 0600 "$backup.new" &&
            cmp -s "$config" "$backup.new" && mv "$backup.new" "$backup" || {
                rm -f "$temporary" "$backup.new"
                return 1
            }
    fi
    chmod 0600 "$temporary" && mv -f "$temporary" "$config" || return 1
    guard_log "Restricted [dvbapi] serverip to 127.0.0.1; original oscam.conf saved locally"
}

deploy() {
    local f
    (cd "$MODDIR" && sha256sum -cs payload.sha256) || return 1
    mkdir -p "$OSCAM_DIR/bin" "$TMP_DIR" "$STATE_DIR" "$CONF_DIR" || return 1
    chmod 0700 "$OSCAM_DIR" "$STATE_DIR" "$TMP_DIR" "$CONF_DIR" || return 1
    install_runtime_file "$MODDIR/bin/ctl.sh" "$OSCAM_DIR/ctl.sh" 0755 || return 1
    install_runtime_file "$MODDIR/bin/oscam" "$OSCAM_BIN" 0755 || return 1
    install_runtime_file "$MODDIR/bin/mtal_dvbapi_bridge" "$BRIDGE_BIN" 0755 || return 1
    for f in oscam.conf oscam.user oscam.server oscam.dvbapi; do
        [ ! -L "$CONF_DIR/$f" ] || return 1
        if [ ! -f "$CONF_DIR/$f" ]; then
            cp "$MODDIR/conf/$f" "$CONF_DIR/$f.new" &&
                chmod 0600 "$CONF_DIR/$f.new" && mv "$CONF_DIR/$f.new" "$CONF_DIR/$f" || return 1
        fi
    done
    for f in "$OSCAM_DIR"/*.log "$OSCAM_DIR"/*.log.prev; do
        if [ -f "$f" ]; then chmod 0600 "$f" || return 1; fi
    done
    migrate_bind
}
