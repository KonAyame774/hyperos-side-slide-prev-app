# shellcheck disable=SC2034
if [ ! "$BOOTMODE" ]; then
  abort "! Install from recovery is not supported. Please install from KernelSU, APatch, or Magisk app."
fi

if [ "$KSU" ]; then
  ui_print "- Root manager: KernelSU (kernel $KSU_KERNEL_VER_CODE / ksud $KSU_VER_CODE)"
elif [ "$APATCH" ]; then
  ui_print "- Root manager: APatch ($APATCH_VER_CODE)"
elif [ "$MAGISK_VER_CODE" ]; then
  ui_print "- Root manager: Magisk ($MAGISK_VER_CODE)"
else
  ui_print "- Root manager: Unknown"
fi

if [ "$ARCH" != "arm64" ]; then
  abort "! Unsupported architecture: $ARCH (only arm64-v8a is supported)"
fi
ui_print "- Architecture: arm64-v8a"

if [ ! -f /system_ext/bin/hyos_spawner ]; then
  abort "! HyperOS 4 Rust Runtime (/system_ext/bin/hyos_spawner) not found on this device"
fi
ui_print "- Detected HyperOS Rust Runtime (/system_ext/bin/hyos_spawner)"

if [ ! -d /data/adb/modules/zygisksu ]; then
  ui_print "*********************************************************"
  ui_print "! WARNING: Zygisk Next (/data/adb/modules/zygisksu) not found!"
  ui_print "! This module requires Zygisk Next v1.5.2+ (HyOS Runtime API v1)."
  ui_print "! Magisk built-in Zygisk must be disabled when using Zygisk Next."
  ui_print "*********************************************************"
fi

set_perm_recursive "$MODPATH" 0 0 0755 0644
set_perm "$MODPATH/action.sh" 0 0 0755
chcon -R u:object_r:system_file:s0 "$MODPATH" 2>/dev/null || true
chcon u:object_r:system_lib_file:s0 "$MODPATH/lib/arm64-v8a/libside_slide_prev_app.so" 2>/dev/null || true

ui_print "- Installed HyperOS Side Slide Prev App. Reboot to activate."
