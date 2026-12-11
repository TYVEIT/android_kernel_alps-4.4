#!/usr/bin/env python3
"""Pack boot.img by replacing ONLY the kernel in a stock boot template.

Unlike pack_bootimg.py (which rebuilds the header from scratch and drops the
signature/ramdisk tail), this script keeps everything from the stock template
byte-for-byte except the kernel region:

    [header v1][gzip(Image) + DTB][ramdisk][signature tail]

Only the kernel region is replaced with the newly built Image.gz, with the
stock DTB appended. header.kernel_size is updated; all other header fields,
the ramdisk, and the signature tail are preserved verbatim.

This is required because the device rejects boot images that lack the stock
signature tail / ramdisk layout (observed: flashed image ignored, old kernel
kept running).

Usage:
    python3 pack_from_template.py \
        --template scripts/packaging/boot_template.img \
        --kernel arch/arm64/boot/Image.gz \
        --out boot.img
"""
import argparse
import struct

PAGE = 2048
HDR_V1 = 0x660  # bootimg header v1 fixed part


def page_align(n, page=PAGE):
    return ((n + page - 1) // page) * page


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--template", required=True, help="stock boot.img template")
    ap.add_argument("--kernel", required=True, help="newly built Image.gz")
    ap.add_argument("--out", default="boot.img")
    args = ap.parse_args()

    tmpl = open(args.template, "rb").read()
    kernel = open(args.kernel, "rb").read()

    if tmpl[:8] != b"ANDROID!":
        raise SystemExit("template is not an Android bootimg")
    if kernel[:2] != b"\x1f\x8b":
        raise SystemExit("kernel is not gzip compressed (expected Image.gz)")

    (magic, ks, ka, rs, ra, ss, sa, tags, page, ver, osv) = \
        struct.unpack_from("<8sIIIIIIIIII", tmpl, 0)
    if page != PAGE:
        raise SystemExit("unsupported page size %d (expected %d)" % (page, PAGE))

    # Extract the stock DTB that is appended right after the gzip kernel.
    kernel_region = tmpl[0x800:0x800 + ks]
    gzip_len = ks
    dtb = b""
    # Find DTB magic; stock layout is gzip(Image) || dtb with no gap.
    dtb_off = kernel_region.find(b"\xd0\x0d\xfe\xed")
    if 0 <= dtb_off < ks:
        dtb = kernel_region[dtb_off:]
        gzip_len = dtb_off
    print("template: kernel_size=%d (gzip=%d + dtb=%d)" %
          (ks, gzip_len, len(dtb)))

    # Everything after the kernel region (ramdisk + signature tail) is kept.
    old_kend = 0x800 + page_align(ks)
    tail = tmpl[old_kend:]
    print("tail (ramdisk + signature) = %d bytes" % len(tail))

    # New kernel blob = new Image.gz + stock DTB (same layout as stock).
    kernel_blob = kernel + dtb
    new_ks = len(kernel_blob)

    # Rebuild header: copy stock header fixed part, update kernel_size only.
    h = bytearray(tmpl[:HDR_V1])
    struct.pack_into("<I", h, 8, new_ks)
    header = bytes(h) + b"\x00" * (PAGE - len(h))

    out = header + kernel_blob + b"\x00" * (page_align(new_ks) - new_ks) + tail
    with open(args.out, "wb") as f:
        f.write(out)

    print("wrote %s (%d bytes)" % (args.out, len(out)))
    print("  kernel_size(field) = %d (gzip %d + dtb %d)" %
          (new_ks, len(kernel), len(dtb)))
    print("  header/ramdisk/signature preserved byte-for-byte")


if __name__ == "__main__":
    main()
