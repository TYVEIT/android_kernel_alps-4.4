#!/system/bin/sh
# Dump persistent kernel boot/panic logs to /cache/port_bootlog.txt.
#
# Why: this device has no recovery and (possibly) no serial console. When the
# kernel hangs during boot, the log stays in a battery-backed RAM region
# (MTK ram_console + pstore/ramoops). Long-press power to reboot, boot into a
# working kernel, then run this script to copy that RAM log into /cache where
# you can pull it with `adb pull /cache/port_bootlog.txt`.
#
# Usage: sh dump_bootlog.sh            -> /cache/port_bootlog.txt
#        sh dump_bootlog.sh /sdcard/x  -> custom destination

OUT="${1:-/cache/port_bootlog.txt}"
mkdir -p "$(dirname "$OUT")"

{
  echo "===== PORT BOOTLOG dump $(date) ====="
  echo "----- marker: is this the ported kernel? -----"
  dmesg 2>/dev/null | grep -a "\[PORT\]" | head -40
  grep -a "\[PORT\]" /proc/last_kmsg 2>/dev/null | head -40

  echo "----- /proc/aed/reboot-reason (previous boot, SRAM, survives reset) -----"
  if [ -r /proc/aed/reboot-reason ]; then
    cat /proc/aed/reboot-reason
  else
    echo "(not present)"
  fi
  echo "----- /proc/last_kmsg (MTK ram_console, survives reboot) -----"
  cat /proc/last_kmsg 2>/dev/null || echo "(not present)"

  echo "----- /sys/fs/pstore (pstore/ramoops) -----"
  if [ ! -d /sys/fs/pstore ]; then
    mkdir -p /sys/fs/pstore 2>/dev/null
    mount -t pstore pstore /sys/fs/pstore 2>/dev/null
  fi
  for f in /sys/fs/pstore/*; do
    [ -f "$f" ] || continue
    echo "--- $f ---"
    cat "$f" 2>/dev/null
  done

  echo "----- current dmesg tail -----"
  dmesg 2>/dev/null | tail -200
} > "$OUT" 2>&1

echo "written: $OUT ($(wc -c < "$OUT" 2>/dev/null) bytes)"
