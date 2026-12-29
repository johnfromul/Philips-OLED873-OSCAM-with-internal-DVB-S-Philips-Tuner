#!/system/bin/sh
# Sourced by the Magisk app. The new runtime is activated on the next boot.
[ "$BOOTMODE" = true ] || abort "! Use the Magisk app on the TV"
[ "$(getprop ro.product.model)" = TPM171E ] || abort "! Expected Philips TPM171E"
[ "$(getprop ro.product.cpu.abi)" = armeabi-v7a ] || abort "! Expected armeabi-v7a"
[ "$API" -ge 21 ] || abort "! Android API 21+ required"
[ -x /data/adb/magisk/busybox ] || abort "! Magisk BusyBox missing"
(cd "$MODPATH" && sha256sum -cs payload.sha256) || abort "! Incomplete or damaged package"
set_perm "$MODPATH/post-fs-data.sh" 0 0 0755
set_perm "$MODPATH/service.sh" 0 0 0755
for f in ctl.sh oscam mtal_dvbapi_bridge; do
    set_perm "$MODPATH/bin/$f" 0 0 0755
done
ui_print "- OSCam TPM171E v1.2 verified. Reboot to activate."
ui_print "- WebIf :8888 unchanged. Local dvbapi 127.0.0.1:9001."
ui_print "- Preserving readers and accounts. Only [dvbapi] serverip is migrated."
