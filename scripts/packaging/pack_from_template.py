#!/usr/bin/env python3
"""Pack boot.img by replacing ONLY the kernel in a stock boot template.

Unlike pack_bootimg.py (which rebuilds the header from scratch and drops the
signature/ramdisk tail), this script keeps everything from the stock template
byte-for-byte except the kernel region:

    boot:    [header v1][gzip(Image) + DTB][signature tail]
    recovery: [header v1][gzip(Image) + DTB][ramdisk][recovery DTBO][signature tail]

Only the kernel region is replaced with the newly built Image.gz, with the
stock DTB appended. header.kernel_size is updated (and for recovery images
with a recovery_dtbo_offset in header v1, that offset is shifted by the
aligned kernel size delta so the DTBO and signature stay reachable). All
other header fields, the ramdisk, DTBO and signature tail are preserved
verbatim.

This is required because the device rejects boot images that lack the stock
signature tail / ramdisk layout (observed: flashed image ignored, old kernel
kept running).

The DTB is located by walking the gzip stream itself (`unused_data`), not by
searching for the 0xD00DFEED magic: the compressed payload can contain that
byte sequence by accident, and a wrong split silently corrupts the image.

Usage:
    python3 pack_from_template.py \
        --template scripts/packaging/boot_template.img \
        --kernel arch/arm64/boot/Image.gz \
        --out boot.img
    python3 pack_from_template.py \
        --template scripts/packaging/recovery_template.img \
        --kernel arch/arm64/boot/Image.gz \
        --out recovery.img --partition-size 25165824
"""
import argparse
import struct
import zlib

PAGE = 2048
HDR_V1 = 0x670  # header v1: 0x660 recovery_dtbo_size/offset, 0x66C header_size
DTB_MAGIC = b"\xd0\x0d\xfe\xed"


def page_align(n, page=PAGE):
    return ((n + page - 1) // page) * page


def split_stock_kernel(region):
    """Return (gzip_len, dtb) for a stock [gzip(Image)][dtb] region."""
    if region[:2] != b"\x1f\x8b":
        raise SystemExit("stock kernel region is not gzip compressed")
    d = zlib.decompressobj(31)
    d.decompress(region)
    d.flush()
    tail = d.unused_data
    gzip_len = len(region) - len(tail)
    if tail[:4] == DTB_MAGIC:
        return gzip_len, tail
    # Fallback for images where the gzip stream is followed by padding.
    off = region.find(DTB_MAGIC, gzip_len)
    if off < 0:
        raise SystemExit("no DTB found after the gzip stream")
    return gzip_len, region[off:]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--template", required=True, help="stock boot.img template")
    ap.add_argument("--kernel", required=True, help="newly built Image.gz")
    ap.add_argument("--out", default="boot.img")
    ap.add_argument("--partition-size", type=int, default=0,
                    help="target boot partition size in bytes. When set, the "
                         "image is padded/truncated to exactly this size. "
                         "Use 25165824 for a 24MB partition.")
    args = ap.parse_args()

    tmpl = open(args.template, "rb").read()
    kernel = open(args.kernel, "rb").read()

    if tmpl[:8] != b"ANDROID!":
        raise SystemExit("template is not an Android bootimg")
    if kernel[:2] != b"\x1f\x8b":
        raise SystemExit("kernel is not gzip compressed (expected Image.gz)")

    (magic, ks, ka, rs, ra, ss, sa, tags, page) = \
        struct.unpack_from("<8s8I", tmpl, 0)
    if page != PAGE:
        raise SystemExit("unsupported page size %d (expected %d)" % (page, PAGE))

    kernel_region = tmpl[0x800:0x800 + ks]
    gzip_len, dtb = split_stock_kernel(kernel_region)
    print("template: kernel_size=%d (gzip=%d + dtb=%d)" %
          (ks, gzip_len, len(dtb)))

    # Everything after the kernel region (ramdisk + signature tail) is kept.
    old_kend = 0x800 + page_align(ks)
    tail = tmpl[old_kend:]
    print("tail (ramdisk + signature) = %d bytes" % len(tail))

    # New kernel blob = new Image.gz + stock DTB (same layout as stock).
    kernel_blob = kernel + dtb
    new_ks = len(kernel_blob)

    # Keep the whole stock first page (header + any vendor extension bytes)
    # and patch kernel_size; byte-identical output for an identical kernel.
    h = bytearray(tmpl[:PAGE])
    struct.pack_into("<I", h, 8, new_ks)

    # Header v1 stores an absolute recovery_dtbo_offset (0x664) pointing to
    # the DTBO after [kernel][ramdisk].  When a bigger kernel shifts the tail,
    # update it by the aligned kernel delta so Magisk/bootloader can still
    # find the recovery DTBO and signature.
    hdr_size = struct.unpack_from("<I", tmpl, 0x66C)[0] if len(tmpl) >= 0x670 else 0
    dtbo_size, dtbo_off = struct.unpack_from("<IQ", tmpl, 0x660) if hdr_size >= 0x670 else (0, 0)
    if dtbo_size:
        delta = page_align(new_ks) - page_align(ks)
        new_dtbo_off = dtbo_off + delta
        struct.pack_into("<Q", h, 0x664, new_dtbo_off)
        print("recovery_dtbo: size=%d offset=%d -> %d (delta=%d)" %
              (dtbo_size, dtbo_off, new_dtbo_off, delta))
    header = bytes(h)

    out = header + kernel_blob + b"\x00" * (page_align(new_ks) - new_ks) + tail
    if dtbo_size:
        if out[new_dtbo_off:new_dtbo_off + 4] != tmpl[dtbo_off:dtbo_off + 4]:
            raise SystemExit("recovery DTBO not found at shifted offset %d" % new_dtbo_off)

    if args.partition_size:
        psize = args.partition_size
        # Tail is [signature blob][megabytes of zeros]; the stock image was
        # padded to fill the whole partition.  Keep the real signature data
        # (non-zero prefix), then pad to the target partition size.
        nz = len(out)
        while nz > 0 and out[nz - 1] == 0:
            nz -= 1
        nz = page_align(nz)
        real = out[:nz]
        if len(real) > psize:
            sys.exit("real data (%d bytes) exceeds target partition (%d)" %
                     (len(real), psize))
        out = real + b"\x00" * (psize - len(real))
        print("partition size: %d bytes (tail trimmed then re-padded)" % psize)

    with open(args.out, "wb") as f:
        f.write(out)

    print("wrote %s (%d bytes)" % (args.out, len(out)))
    print("  kernel_size(field) = %d (gzip %d + dtb %d)" %
          (new_ks, len(kernel), len(dtb)))
    print("  header/ramdisk/signature preserved byte-for-byte")


if __name__ == "__main__":
    main()
