#!/sbin/sh
# customize.sh — Installs OSCam + mtal_dvbapi_bridge into /data/adb/oscam (no /system overlay)
SKIPUNZIP=0

ABI=$(getprop ro.product.cpu.abi)
if [ "$ABI" != "armeabi-v7a" ]; then
    abort "! Unsupported ABI: $ABI (expected armeabi-v7a)"
fi

mkdir -p /data/adb/oscam/bin /data/adb/oscam/conf /data/adb/oscam/tmp /data/adb/oscam/state
cp "$MODPATH/bin/oscam" /data/adb/oscam/bin/oscam
cp "$MODPATH/bin/mtal_dvbapi_bridge" /data/adb/oscam/bin/mtal_dvbapi_bridge
cp "$MODPATH/bin/ctl.sh" /data/adb/oscam/ctl.sh
chmod 0755 /data/adb/oscam/bin/oscam /data/adb/oscam/bin/mtal_dvbapi_bridge /data/adb/oscam/ctl.sh

for f in oscam.conf oscam.user oscam.server oscam.dvbapi; do
    if [ ! -f "/data/adb/oscam/conf/$f" ]; then
        cp "$MODPATH/conf/$f" "/data/adb/oscam/conf/$f"
    fi
done

set_perm "$MODPATH/post-fs-data.sh" 0 0 0755
set_perm "$MODPATH/service.sh" 0 0 0755
rm -f "$MODPATH/boot_attempts" /data/adb/oscam/state/session.active /data/adb/oscam/state/manual_stop

ui_print "- Installed OSCam 2.26.12 + mtal_dvbapi_bridge v1.1 to /data/adb/oscam"
ui_print "- Preserved existing /data/adb/oscam/conf/* files"
ui_print "- WebIf: http://<TV-IP>:8888 | dvbapi TCP: 127.0.0.1:9001"
ui_print "- Guards active: 60s soak anti-bootloop, 24h unexpected-reboot guard, standby-aware watchdog"
