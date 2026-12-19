#!/usr/bin/env python3
"""Decode [PORT] persistent boot markers from /proc/aed/reboot-reason.

Usage:
    decode_bootmark.py <reboot-reason.txt> [vmlinux-or-stock-reconstructed.elf]

The ported kernel records, in the MTK ram_console SRAM that survives a reset:
  last async function : 0x504f5254_<stage>   ("PORT" magic + stage number)
  last sync function  : jiffies at the marker
  last init function  : address of the initcall that was running
  Kernel Offset       : KASLR offset (recorded right after console_init)

Read /proc/aed/reboot-reason from the *stock* kernel after one boot loop of
the ported kernel - that file shows the saved state of the previous boot.
"""
import re
import subprocess
import sys

STAGES = {
    0x01: 'start_kernel: console_init() done, ram_console ready',
    0x02: 'rest_init() entered',
    0x03: 'start_kernel: mm_init() done (early SRAM marker active)',
    0x04: 'start_kernel: sched_init() done',
    0x05: 'start_kernel: init_IRQ() done',
    0x06: 'start_kernel: time_init() done',
    0x07: 'start_kernel: right before console_init()',
    0x10: 'kernel_init_freeable: kthreadd done',
    0x11: 'kernel_init_freeable: do_pre_smp_initcalls() done',
    0x12: 'kernel_init_freeable: smp_init() done',
    0x13: 'kernel_init_freeable: before do_basic_setup()',
    0x14: 'kernel_init_freeable: after do_basic_setup()',
    0x15: 'kernel_init_freeable: namespace/console ready',
    0x16: 'kernel_init_freeable: integrity_load_keys + default modules done',
    0x20: 'do_basic_setup(): start',
    0x21: 'do_basic_setup(): do_initcalls() done',
    0x1ff: 'do_initcalls(): all initcall levels done',
    0x30: 'kernel_init(): entry',
    0x31: 'kernel_init(): kernel_init_freeable() returned',
    0x32: 'kernel_init(): async_synchronize_full() done',
    0x33: 'kernel_init(): system_state = SYSTEM_RUNNING',
    0x34: 'kernel_init(): about to run /init (or fallback)',
}
LEVELS = ['early', 'core', 'postcore', 'arch', 'subsys', 'fs', 'device', 'late']


def load_symbols(path):
    """Return [(addr, name)] sorted by address, from an ELF or System.map."""
    syms = []
    if path.endswith('.map'):
        for line in open(path, errors='replace'):
            p = line.split()
            if len(p) == 3:
                try:
                    syms.append((int(p[0], 16), p[2]))
                except ValueError:
                    pass
    else:
        nm = 'aarch64-linux-gnu-nm'
        try:
            out = subprocess.check_output([nm, '-n', path], text=True,
                                          errors='replace')
        except (OSError, subprocess.CalledProcessError):
            out = subprocess.check_output(['nm', '-n', path], text=True,
                                          errors='replace')
        for line in out.splitlines():
            p = line.split()
            if len(p) >= 3:
                try:
                    syms.append((int(p[0], 16), ' '.join(p[2:])))
                except ValueError:
                    pass
    syms.sort()
    return syms


def lookup(syms, addr):
    lo, hi = 0, len(syms)
    while lo < hi:
        mid = (lo + hi) // 2
        if syms[mid][0] <= addr:
            lo = mid + 1
        else:
            hi = mid
    if not lo:
        return None
    a, n = syms[lo - 1]
    return ('%s+0x%x' % (n, addr - a)) if addr != a else n


def decode(text, syms):
    m = re.search(r'last async function:\s*0x([0-9a-fA-F]+)', text)
    stage = None
    if m:
        val = int(m.group(1), 16)
        if (val >> 32) == 0x504f5254:
            stage = val & 0xffffffff
        print('last async function: 0x%x' % val)
        if stage is not None:
            if stage & 0xff00 == 0x100 and (stage & 0xff) < len(LEVELS):
                name = 'do_initcall_level(%d = %s)' % (
                    stage & 0xff, LEVELS[stage & 0xff])
            else:
                name = STAGES.get(stage, 'unknown stage')
            print('  -> PORT stage 0x%x : %s' % (stage, name))
        else:
            print('  -> not a PORT marker (0x504f5254 in high 32 bits)')
    m = re.search(r'last sync function:\s*0x([0-9a-fA-F]+)', text)
    if m:
        print('last sync function: %s (saved jiffies if stage marker active)'
              % m.group(1))

    offset = None
    m = re.search(r'Kernel Offset:\s*0x([0-9a-fA-F]+)', text)
    if m:
        v = int(m.group(1), 16)
        # ram_console_init_val() seeds these sentinels until a real offset is
        # recorded (by ipanic or by port_mark_kaslr()).
        if v not in (0, 0xecab1e, 0xd15ab1e):
            offset = v
            print('Kernel Offset: 0x%x' % v)
        else:
            print('Kernel Offset: 0x%x (sentinel: not recorded)' % v)

    m = re.search(r'last init function:\s*0x([0-9a-fA-F]+)', text)
    if not m or not syms:
        return
    addr = int(m.group(1), 16)
    if addr == 0xffffffffffffffff or addr == 0:
        print('last init function: 0x%x (no initcall was running / all done)'
              % addr)
        return
    print('last init function: 0x%x' % addr)
    if offset is not None:
        link = (addr - offset) & ((1 << 64) - 1)
        hit = lookup(syms, link)
        print('  link address 0x%x -> %s' % (link, hit))
        return
    # No KASLR offset: arm64 KASLR shifts the whole image by a multiple of
    # 2 MiB. Find symbols whose low 21 bits match and whose delta is sane.
    cands = []
    for a, n in syms:
        d = addr - a
        if 0 <= d < 0x40000000 and (d & 0x1fffff) == 0:
            cands.append((a, n, d))
    if len(cands) == 1:
        a, n, d = cands[0]
        print('  KASLR-agnostic match: %s (offset 0x%x)' % (n, d))
    elif cands:
        print('  KASLR-agnostic candidates (pick the initcall name):')
        for a, n, d in cands[:20]:
            print('    0x%x %s (+0x%x)' % (a, n, d))
    else:
        near = lookup(syms, addr & 0xffffffff)
        print('  no exact match; low-32 lookup: %s' % near)


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        sys.exit(2)
    text = open(sys.argv[1], errors='replace').read()
    syms = load_symbols(sys.argv[2]) if len(sys.argv) > 2 else []
    decode(text, syms)


if __name__ == '__main__':
    main()
