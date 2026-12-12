#!/usr/bin/env python3
"""Compare two Android/MTK boot.img files and print the differences that
matter when porting a closed-source kernel to an open-source tree.

It reports, for each image:
  * header fields (page size, kernel/ramdisk sizes, cmdline, id, os_version)
  * kernel version string (Linux version X (builder) ... date)
  * size of the appended DTB and its SHA-256
  * SHA-256 of the region after the kernel (ramdisk / signature tail)

and, when both images embed an IKCONFIG (CONFIG_IKCONFIG=y), the diff of
their kernel configurations.

Usage:
    python3 scripts/packaging/bootdiff.py stock_v1.img stock_v2.img
    python3 scripts/packaging/bootdiff.py --configs boot.img
"""
import argparse
import gzip
import hashlib
import re
import struct
import sys
import zlib


def sha(b):
    return hashlib.sha256(b).hexdigest()[:16]


class BootImage:
    def __init__(self, path):
        self.path = path
        self.raw = open(path, "rb").read()
        if self.raw[:8] != b"ANDROID!":
            raise SystemExit("%s: not an Android boot image" % path)

        (self.ksize, self.kaddr, self.rsize, self.raddr, self.ssize, self.saddr,
         self.tags, self.page) = struct.unpack_from("<8I", self.raw, 8)

        # v0/v1 fixed header: magic(8) + 8 u32 + header_version(4) + os_version(4)
        # then name[16] @0x30, cmdline[512] @0x40, id[8] @0x240
        self.os_version = struct.unpack_from("<I", self.raw, 0x2C)[0]
        self.name = self.raw[0x30:0x40].rstrip(b"\0").decode(errors="replace")
        self.cmdline = self.raw[0x40:0x240].split(b"\0")[0].decode(errors="replace")
        self.id = self.raw[0x240:0x260].hex()

        # kernel region starts at the first page boundary
        self.koff = self.page
        self.kernel = self.raw[self.koff:self.koff + self.ksize]

        self.image = self._gunzip()
        self.dtb = b""
        self.version = ""
        self.config = {}

        if self.image is not None:
            m = re.search(rb"Linux version [^\x00]{0,400}", self.image)
            if m:
                self.version = m.group().decode(errors="replace")
            self.dtb = self._find_dtb()
            self.config = self._extract_config()

        self.tail = self.raw[self._align(self.koff + self.ksize):]

    def _align(self, n):
        return ((n + self.page - 1) // self.page) * self.page

    def _gunzip(self):
        if self.kernel[:2] != b"\x1f\x8b":
            return None
        d = zlib.decompressobj(31)
        try:
            out = d.decompress(self.kernel) + d.flush()
        except zlib.error:
            return None
        self.gzip_tail = d.unused_data
        return out

    def _find_dtb(self):
        # The stock layout is gzip(Image) || dtb, with the dtb *inside* the
        # kernel region (so header.kernel_size covers both).
        tail = getattr(self, "gzip_tail", b"")
        if tail[:4] == b"\xd0\x0d\xfe\xed":
            return tail
        off = self.kernel.find(b"\xd0\x0d\xfe\xed")
        if off > 0:
            return self.kernel[off:]
        return b""

    def _extract_config(self):
        img = self.image
        s = img.find(b"IKCFG_ST")
        e = img.find(b"IKCFG_ED", s + 1) if s >= 0 else -1
        if s < 0 or e < 0:
            return {}
        try:
            txt = gzip.decompress(img[s + 8:e]).decode(errors="replace")
        except Exception:
            return {}
        cfg = {}
        for line in txt.splitlines():
            line = line.strip()
            if line.startswith("# CONFIG_") and line.endswith(" is not set"):
                cfg[line[2:-11]] = "n"
            elif line.startswith("CONFIG_") and "=" in line:
                k, v = line.split("=", 1)
                cfg[k] = v
        return cfg

    def describe(self, label):
        print("== %s: %s" % (label, self.path))
        print("   size            %d bytes" % len(self.raw))
        print("   page / os_ver   %d / %d" % (self.page, self.os_version))
        print("   kernel_size     %d (gzip %d + dtb %d)"
              % (self.ksize, self.ksize - len(self.dtb), len(self.dtb)))
        print("   ramdisk_size    %d" % self.rsize)
        print("   cmdline         %s" % (self.cmdline or "(empty)"))
        print("   id              %s" % self.id)
        print("   tail            %d bytes, sha %s" % (len(self.tail), sha(self.tail)))
        print("   dtb             sha %s" % sha(self.dtb))
        print("   config symbols  %d" % len(self.config))
        print("   version         %s" % (self.version or "(no version string)"))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("images", nargs="+")
    ap.add_argument("--configs", action="store_true",
                    help="also print the full config diff")
    args = ap.parse_args()

    imgs = [BootImage(p) for p in args.images]
    for i, img in enumerate(imgs):
        img.describe("image %d" % (i + 1))
        print()

    if len(imgs) != 2:
        return 0

    a, b = imgs
    print("== verdict")
    print("   kernel version : %s" % ("SAME" if a.version == b.version else "DIFFERENT"))
    print("   dtb            : %s" % ("SAME" if a.dtb == b.dtb else "DIFFERENT"))
    print("   header/cmdline : %s" % ("SAME" if (a.cmdline, a.id, a.page, a.koff, a.rsize) ==
                                      (b.cmdline, b.id, b.page, b.koff, b.rsize) else "DIFFERENT"))
    print("   tail/signature : %s" % ("SAME" if a.tail == b.tail else "DIFFERENT"))
    print("   whole file     : %s" % ("SAME" if a.raw == b.raw else "DIFFERENT"))

    if a.config and b.config:
        only_a = sorted(set(a.config) - set(b.config))
        only_b = sorted(set(b.config) - set(a.config))
        diff = sorted((k, a.config[k], b.config[k]) for k in a.config
                      if k in b.config and a.config[k] != b.config[k])
        print("\n== config: %d symbols only in image 1, %d only in image 2, %d changed"
              % (len(only_a), len(only_b), len(diff)))
        if args.configs:
            for k in only_a:
                print("   - %-45s %s" % (k, a.config[k]))
            for k in only_b:
                print("   + %-45s %s" % (k, b.config[k]))
            for k, x, y in diff:
                print("   ~ %-45s %s -> %s" % (k, x, y))
        else:
            for k in (only_a + only_b)[:20]:
                print("   ! %s" % k)
            for k, x, y in diff[:20]:
                print("   ~ %-45s %s -> %s" % (k, x, y))
            if len(only_a) + len(only_b) + len(diff) > 40:
                print("   ... use --configs for the full list")
    return 0


if __name__ == "__main__":
    sys.exit(main())
