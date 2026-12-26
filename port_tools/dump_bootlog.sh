#!/system/bin/sh
# ============================================================================
# dump_bootlog.sh (v2) - persistent boot/panic log extractor for
# k39tv1_64_bsp (MT6739) kernel port bring-up.
#
# Usage (on the device, in a working system booted AFTER the failed boot):
#     sh dump_bootlog.sh
#     sh dump_bootlog.sh /sdcard/Download/my_dump.txt
#
# The dump is written to /sdcard/Download/port_bootlog.txt by default, so it
# can be pulled with:
#     adb pull /sdcard/Download/port_bootlog.txt
#
# IMPORTANT (SRAM lifetime):
#   The only persistent "previous boot" data that stock userspace can read is
#   the SRAM ram_console block at 0x0010DC00 (2 KiB):
#       /proc/aed/reboot-reason   -> last async func = 0x504f5254_<stage>
#                                    last init func  = address of the initcall
#                                    Kernel Offset   = KASLR offset
#       /proc/last_kmsg           -> ram_console buffer of the previous boot
#   This block is overwritten by the NEXT kernel boot.  You MUST run this
#   script on the FIRST boot after the failing boot, and you MUST NOT power
#   the device off (long-press power) in between: a full power loss clears
#   both SRAM and DRAM.  Reset via watchdog / key-combo -> fastboot instead.
# ============================================================================

OUT="${1:-}"
SYSMAP="${2:-}"

if [ -z "$OUT" ]; then
  if [ -d /sdcard/Download ] && [ -w /sdcard/Download ]; then
    OUT=/sdcard/Download/port_bootlog.txt
  elif [ -d /sdcard ] && [ -w /sdcard ]; then
    OUT=/sdcard/port_bootlog.txt
  elif [ -w /cache ]; then
    OUT=/cache/port_bootlog.txt
  else
    OUT=/data/local/tmp/port_bootlog.txt
  fi
fi
mkdir -p "$(dirname "$OUT")" 2>/dev/null || true

# --- tiny helpers -----------------------------------------------------------
AM_ROOT=0
[ "$(id -u 2>/dev/null)" = "0" ] && AM_ROOT=1
SU_CMD=""
if [ "$AM_ROOT" = 0 ] && command -v su >/dev/null 2>&1; then
  if su -c true >/dev/null 2>&1; then SU_CMD="su -c"; fi
fi

readfile() { # $1 = path
  if [ -r "$1" ]; then
    cat "$1" 2>/dev/null
  elif [ -n "$SU_CMD" ]; then
    $SU_CMD "cat '$1'" 2>/dev/null
  fi
}

readsize() { # $1 = path -> byte count or empty
  if [ -r "$1" ]; then
    wc -c < "$1" 2>/dev/null | tr -d ' '
  elif [ -n "$SU_CMD" ]; then
    $SU_CMD "wc -c < '$1'" 2>/dev/null | tr -d ' '
  fi
}

hr() { echo; echo "==================== $* ===================="; }

show_file() { # $1 = title, $2 = path, $3 = max bytes (default 262144)
  _max="${3:-262144}"
  echo
  echo "--- $1: $2 ---"
  if [ ! -e "$2" ]; then
    echo "(missing)"
    return 0
  fi
  _sz=$(readsize "$2")
  echo "(size=${_sz:-?} bytes)"
  readfile "$2" | head -c "$_max" 2>/dev/null
  echo
}

decode_stage() { # $1 = 64-bit hex value like 0x504f5254... or 0x0
  _v="$1"
  [ -z "$_v" ] && return 0
  _val=$((_v))
  _hi=$(((_val >> 32) & 0xffffffff))
  _st=$((_val & 0xffffffff))
  if [ "$_hi" != "1347375700" ]; then   # 0x504f5254
    echo "  -> not a [PORT] marker (high32=0x$(printf '%x' $_hi))"
    return 0
  fi
  case "$_st" in
    1)  _name="start_kernel: console_init() done" ;;
    2)  _name="rest_init() entered" ;;
    3)  _name="start_kernel: after mm_init() (early SRAM marker)" ;;
    4)  _name="start_kernel: sched_init() done" ;;
    5)  _name="start_kernel: init_IRQ() done" ;;
    6)  _name="start_kernel: time_init() done" ;;
    7)  _name="start_kernel: right before console_init()" ;;
    16) _name="kernel_init_freeable: kthreadd done" ;;
    17) _name="kernel_init_freeable: do_pre_smp_initcalls done" ;;
    18) _name="kernel_init_freeable: smp_init() done" ;;
    19) _name="kernel_init_freeable: before do_basic_setup()" ;;
    20) _name="kernel_init_freeable: after do_basic_setup()" ;;
    21) _name="kernel_init_freeable: namespace/console ready" ;;
    22) _name="kernel_init_freeable: integrity_load_keys done" ;;
    32) _name="do_basic_setup(): start" ;;
    33) _name="do_basic_setup(): do_initcalls() done" ;;
    511) _name="do_initcalls(): all levels done" ;;
    48) _name="kernel_init(): entry" ;;
    49) _name="kernel_init(): kernel_init_freeable() returned" ;;
    50) _name="kernel_init(): async_synchronize_full() done" ;;
    51) _name="kernel_init(): system_state=SYSTEM_RUNNING" ;;
    52) _name="kernel_init(): about to run /init" ;;
    *)
      if [ $((_st & 0xff00)) = 256 ]; then
        _lvl=$((_st & 0xff))
        case "$_lvl" in
          0) _l="early";; 1) _l="core";; 2) _l="postcore";; 3) _l="arch";;
          4) _l="subsys";; 5) _l="fs";; 6) _l="device";; 7) _l="late";;
          *) _l="?";;
        esac
        _name="do_initcalls: in level $_lvl ($_l) -> look at last_init_func!"
      else
        _name="unknown stage"
      fi
      ;;
  esac
  echo "  -> PORT stage 0x$(printf '%x' $_st) : $_name"

  case "$_st" in
    1|2|3|4|5|6|7|16|17|18|19|20|21|22|32|33|511|48|49|50|51|52) : ;;
    *)
      if [ $((_st & 0xff00)) = 256 ]; then
        echo "  -> the hang/crash happened inside an initcall of this level;"
        echo "     resolve 'last init function' with scripts/packaging/decode_bootmark.py"
        echo "     <this dump> <System.map>."
      fi
      ;;
  esac
}

# ============================================================================
{
  echo "===== PORT BOOTLOG dump v2 $(date) ====="

  hr "0. environment (the kernel currently running = the working one)"
  echo "uname   : $(uname -a 2>&1)"
  echo "id      : $(id 2>&1)"
  echo "uptime  : $(uptime 2>&1)"
  echo "/proc/version:"
  cat /proc/version 2>/dev/null
  echo "/proc/cmdline:"
  cat /proc/cmdline 2>/dev/null
  echo "build props:"
  getprop ro.product.device 2>/dev/null
  getprop ro.build.type 2>/dev/null
  getprop ro.build.fingerprint 2>/dev/null
  echo "is ported kernel running now? [PORT] lines in current dmesg:"
  _portcur=$(dmesg 2>/dev/null | grep -ac '\[PORT\]')
  echo "  count=${_portcur:-?}"
  dmesg 2>/dev/null | grep -a '\[PORT\]' | head -40

  # -------------------------------------------------------------------------
  hr "1. VERDICT of the previous boot (SRAM markers)"
  _rr_txt=$(readfile /proc/aed/reboot-reason)
  if [ -n "$_rr_txt" ]; then
    _async=$(printf '%s\n' "$_rr_txt" | grep -a 'last async function:' | head -1 | awk '{print $NF}')
    _sync=$(printf '%s\n' "$_rr_txt" | grep -a 'last sync function:' | head -1 | awk '{print $NF}')
    _init=$(printf '%s\n' "$_rr_txt" | grep -a 'last init function:' | head -1 | awk '{print $NF}')
    _kaslr=$(printf '%s\n' "$_rr_txt" | grep -a 'Kernel Offset:' | head -1 | awk '{print $NF}')
    _pmic=$(printf '%s\n' "$_rr_txt" | grep -a 'pmic & external buck:' | head -1 | awk '{print $NF}')
    echo "last async function : ${_async:-<none>}"
    decode_stage "$_async"
    echo "last sync function  : ${_sync:-<none>}   (jiffies at the marker)"
    echo "last init function  : ${_init:-<none>}   (address of the initcall that was running)"
    echo "Kernel Offset       : ${_kaslr:-<none>}"
    echo "pmic_ext_buck       : ${_pmic:-<none>}   (a Linux boot's init_val writes 0xff)"
    case "$_async" in
      0x504f5254*|0X504F5254*) echo "RESULT: [PORT] marker FOUND -> the previous boot was the ported kernel." ;;
      *)
        if [ "${_async:-0x0}" = "0x0" ] && [ "${_init:-0x0}" = "0x0" ] && \
           [ "${_kaslr:-0x0}" = "0x0" ] && [ "${_pmic:-0x0}" = "0x0" ]; then
          echo "RESULT: ALL-ZERO ram_console block."
          echo "  Every field is 0, including the init_val sentinels (pmic_ext_buck"
          echo "  would be 0xff and Kernel Offset 0xecab1e after ANY Linux boot)."
          echo "  => at the start of THIS boot the SRAM block at 0x0010DC00 had an"
          echo "  invalid header, so the current kernel zeroed it and copied zeros"
          echo "  into ram_console_old.  The previous boot's markers are GONE:"
          echo "  SRAM was cleared by power-off / reset type / extra reboot or the"
          echo "  flash tool, or this is not the first boot after the failure."
        else
          echo "RESULT: NO [PORT] marker in this SRAM block (but other Linux"
          echo "  fields are non-zero). Previous boot may have been stock, or"
          echo "  the ported kernel's ram_console_init died before restoring."
        fi
        echo "  Re-do: flash ported boot -> reach penguins -> warm reset only (no"
        echo "  long-press power-off) -> flash stock boot -> FIRST stock boot ->"
        echo "  run this script immediately." ;;
    esac
  else
    echo "/proc/aed/reboot-reason not readable/missing."
  fi

  # -------------------------------------------------------------------------
  hr "2. /proc/aed/reboot-reason (raw, previous boot, SRAM at 0x0010DC00)"
  readfile /proc/aed/reboot-reason

  hr "3. /proc/last_kmsg (previous boot ram_console buffer)"
  show_file "last_kmsg" /proc/last_kmsg 262144
  echo "NOTE: with CONFIG_PSTORE=y this tree does NOT register the ram_console"
  echo "console, and pstore_bconsole_write() is a no-op while psinfo==NULL."
  echo "So last_kmsg usually only shows the 2-line header - that is expected."

  # -------------------------------------------------------------------------
  hr "4. /proc/aed directory and small text files"
  if [ -d /proc/aed ]; then
    ls -l /proc/aed 2>/dev/null
    for f in /proc/aed/*; do
      [ -f "$f" ] || continue
      sz=$(readsize "$f")
      [ -z "$sz" ] && continue
      [ "$sz" -gt 65536 ] && { echo "--- $f ($sz bytes, skipped) ---"; continue; }
      echo "--- $f ($sz bytes) ---"
      readfile "$f" | head -c 65536
      echo
    done
  else
    echo "(no /proc/aed)"
  fi

  # -------------------------------------------------------------------------
  hr "5. /sys/fs/pstore (usually empty in this kernel - see note)"
  if [ ! -d /sys/fs/pstore ]; then
    mkdir -p /sys/fs/pstore 2>/dev/null
    mount -t pstore pstore /sys/fs/pstore 2>/dev/null
  fi
  ls -l /sys/fs/pstore 2>/dev/null
  _n=0
  for f in /sys/fs/pstore/*; do
    [ -f "$f" ] || continue
    _n=$((_n+1))
    echo "--- $f ($(readsize "$f") bytes) ---"
    readfile "$f" | head -c 524288
    echo
  done
  [ "$_n" = 0 ] && echo "(empty)"
  echo "NOTE: stock DTB has reserved-memory compatible=\"mediatek,pstore\" but"
  echo "NO node compatible=\"ramoops\"; this tree never calls pstore_register()"
  echo "for it, so pstore stays empty. Do not rely on this section."

  # -------------------------------------------------------------------------
  hr "6. device-tree facts (bootargs / reserved-memory / ramoops)"
  if [ -r /proc/device-tree/chosen/bootargs ]; then
    echo -n "chosen/bootargs: "; tr -d '\000' < /proc/device-tree/chosen/bootargs; echo
  fi
  if [ -d /proc/device-tree/reserved-memory ]; then
    echo "reserved-memory nodes:"
    ls /proc/device-tree/reserved-memory 2>/dev/null
    for d in /proc/device-tree/reserved-memory/*; do
      [ -d "$d" ] || continue
      echo "  $(basename "$d"): compatible=$(tr -d '\000' < "$d/compatible" 2>/dev/null)"
    done
  fi
  if [ -e /proc/device-tree/ramoops ]; then
    echo "ramoops DT node: present"
  else
    echo "ramoops DT node: ABSENT -> CONFIG_PSTORE_RAM cannot probe"
  fi

  # -------------------------------------------------------------------------
  hr "7. /proc/bootprof (MTK previous-boot initcall profile) and mtprof"
  show_file "bootprof" /proc/bootprof 131072
  for f in /proc/bootprof* /proc/mtprof/* /sys/kernel/mtprof/*; do
    [ -f "$f" ] || continue
    case "$f" in
      /proc/bootprof) : ;;
      *) echo "--- $f ($(readsize "$f") bytes) ---"; readfile "$f" | head -c 65536; echo ;;
    esac
  done

  # -------------------------------------------------------------------------
  hr "8. MTK AEE / mrdump / crash logs left on userdata"
  for d in /data/aee_exp /data/vendor/aee /data/misc/aee /data/aed \
           /data/mrdump /data/vendor/mrdump /data/vendor/mtklog \
           /data/mtklog /data/debuglogger /cache/aee /sdcard/aee; do
    [ -d "$d" ] || continue
    echo
    echo "--- dir: $d ---"
    ls -lt "$d" 2>/dev/null | head -30
    _c=0
    for f in "$d"/*; do
      [ -f "$f" ] || continue
      sz=$(readsize "$f")
      [ -z "$sz" ] && continue
      [ "$sz" -gt 131072 ] && { echo "  (skip large file) $f ($sz bytes)"; continue; }
      case "$f" in
        *.txt|*.log|*.dmp|*/*_exp|*/SYS_*|*/*_LOG|*/*_DB)
          _c=$((_c+1)); [ "$_c" -gt 4 ] && break
          echo "--- $f ($sz bytes) ---"
          readfile "$f" | head -c 131072
          echo ;;
      esac
    done
  done

  # -------------------------------------------------------------------------
  hr "9. Android crash buffer (logcat -b crash)"
  if command -v logcat >/dev/null 2>&1; then
    logcat -b crash -d 2>/dev/null | tail -120
  else
    echo "(no logcat)"
  fi

  # -------------------------------------------------------------------------
  hr "10. current dmesg: fault/panic/display/PORT lines"
  dmesg 2>/dev/null | grep -aiE \
    '\[PORT\]|panic|Oops|BUG:|WARNING:|unable to handle|Call trace|PC is at|\[<[0-9a-f]+\]>|Internal error|SError|kernel BUG|WDT|watchdog|hang|Kernel Offset|mtkfb|primary_display|fbcon|Console: switching|backlight|lcm|disp' \
    | tail -250

  hr "11. current dmesg tail (last 400 lines)"
  dmesg 2>/dev/null | tail -400

  hr "12. end of dump"
  echo "run this on the FIRST boot after the failing boot (do not power off in between)."
  if [ -n "$SYSMAP" ]; then
    echo "System.map argument was given: $SYSMAP (resolve last_init_func on PC with decode_bootmark.py)"
  fi
} > "$OUT" 2>&1

# copy to a second stable place when possible
if [ "$OUT" != "/cache/port_bootlog.txt" ] && [ -w /cache ] 2>/dev/null; then
  cp "$OUT" /cache/port_bootlog.txt 2>/dev/null || true
fi

echo "written: $OUT ($(wc -c < "$OUT" 2>/dev/null) bytes)"
echo "pull with: adb pull $OUT"
