#!/usr/bin/env python3
"""Report which symbols of a config file this source tree cannot honour.

A defconfig that mentions a CONFIG_* symbol the tree's Kconfig does not
define is silently dropped by `make olddefconfig`. That is how a port
loses hardware without any build error: the symbol is not "unknown" to
the build, it simply never reaches the generated .config.

This tool resolves a config against the tree and prints:

  * UNKNOWN  - symbol in the input that the tree's Kconfig does not know
  * CHANGED  - symbol whose value the tree forces to something else

Usage:
    python3 scripts/packaging/check_config_gap.py \
        arch/arm64/configs/k39tv1_64_bsp_stock_defconfig

Exit status: 0 = no unknown symbols, 1 = at least one unknown symbol.
"""
import argparse
import os
import shutil
import subprocess
import sys
import tempfile

ARCH = "arm64"


def parse(path):
    out = {}
    with open(path, errors="replace") as f:
        for line in f:
            line = line.strip()
            if line.startswith("# CONFIG_") and line.endswith(" is not set"):
                out[line[len("# "):-len(" is not set")]] = "n"
            elif line.startswith("CONFIG_") and "=" in line:
                k, v = line.split("=", 1)
                out[k] = v
    return out


def resolve(tree, config):
    tmp = tempfile.mkdtemp(prefix="cfggap-")
    try:
        shutil.copyfile(config, os.path.join(tmp, ".config"))
        env = dict(os.environ, ARCH=ARCH)
        subprocess.run(
            ["make", "-s", "O=" + tmp, "olddefconfig"],
            cwd=tree, env=env, check=True,
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
        )
        return parse(os.path.join(tmp, ".config"))
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("config", nargs="+", help="defconfig / .config to check")
    ap.add_argument("--tree", default=".", help="kernel tree (default: .)")
    ap.add_argument("--allow", action="append", default=[],
                    help="symbol to ignore (repeatable)")
    ap.add_argument("--allow-file", default=None,
                    help="file with one allowed symbol per line, # comments ok")
    args = ap.parse_args()

    tree = os.path.abspath(args.tree)
    allowed = set(args.allow)
    if args.allow_file and os.path.exists(args.allow_file):
        for line in open(args.allow_file):
            line = line.split("#")[0].strip()
            if line:
                allowed.add(line)
    rc = 0

    for cfg in args.config:
        want = parse(cfg)
        got = resolve(tree, cfg)
        unknown = sorted(k for k in want if k not in got and k not in allowed)
        ignored = sorted(k for k in want if k not in got and k in allowed)
        changed = sorted(
            (k, want[k], got[k]) for k in want if k in got and want[k] != got[k]
        )

        print("== %s (%d symbols)" % (cfg, len(want)))
        print("   UNKNOWN %d (allowed/ignored: %d)" % (len(unknown), len(ignored)))
        for k in unknown:
            print("     %-45s want %s" % (k, want[k]))
        print("   CHANGED %d" % len(changed))
        for k, a, b in changed:
            print("     %-45s %s -> %s" % (k, a, b))
        if unknown:
            rc = 1
    return rc


if __name__ == "__main__":
    sys.exit(main())
