#!/usr/bin/env python3
"""Pack a boot.img (Android bootimg header v1) for k39tv1_64_bsp / MT6739.

Rebuilds the boot image header from the exact fields of the original stock
boot.img, so the resulting image is structurally identical to stock. The
kernel is the newly built Image.gz; the DTB is appended exactly as stock
(CONFIG_BUILD_ARM64_APPENDED_DTB_IMAGE).

Usage:
    python3 pack_bootimg.py --kernel Image.gz --dtb <dtb.bin> --out boot.img
"""
import argparse
import struct

BOOT_MAGIC = b"ANDROID!"

# Exact header fields recovered from the stock boot.bin (header v1).
KERNEL_ADDR = 0x40080000
RAMDISK_ADDR = 0x45000000
SECOND_ADDR = 0x40F00000
TAGS_ADDR = 0x44000000
PAGE_SIZE = 2048
HEADER_VERSION = 1
OS_VERSION = 0x12000135
NAME = b""
CMDLINE = (
    b"bootopt=64S3,32N2,64N2 buildvariant=user "
    b"veritykeyid=id:7e4333f9bba00adfe0ede979e28ed1920492b40f"
)
# Stock image id (32 bytes); keep identical to stock.
IMAGE_ID = bytes.fromhex(
    "49c2108600e05d00efb0d097be8c1e87dc681916000000000000000000000000"
)
EXTRA_CMDLINE = b""


def pad(data, page_size, fill=b"\x00"):
    rem = len(data) % page_size
    if rem == 0:
        return data
    return data + fill * (page_size - rem)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--kernel", required=True, help="built Image.gz")
    ap.add_argument("--dtb", required=True, help="DTB blob appended to kernel")
    ap.add_argument("--out", default="boot.img")
    ap.add_argument("--cmdline", default=None,
                    help="override cmdline (advanced)")
    args = ap.parse_args()

    kernel = open(args.kernel, "rb").read()
    dtb = open(args.dtb, "rb").read()
    cmdline = args.cmdline.encode() if args.cmdline else CMDLINE

    # Stock layout (verified byte-for-byte from stock boot.bin):
    #   kernel region = gzip_image || dtb   (no padding between them)
    #   header kernel_size = len(gzip) + len(dtb)
    #   the whole kernel region is then padded to PAGE_SIZE in the image.
    kernel_blob = kernel + dtb
    kernel_size = len(kernel_blob)
    kernel_payload = pad(kernel_blob, PAGE_SIZE)

    h = bytearray()
    h += BOOT_MAGIC
    h += struct.pack("<IIIIIIIIII",
                     kernel_size, KERNEL_ADDR,
                     0, RAMDISK_ADDR,
                     0, SECOND_ADDR,
                     TAGS_ADDR, PAGE_SIZE,
                     HEADER_VERSION, OS_VERSION)
    h += NAME.ljust(16, b"\x00")
    h += cmdline.ljust(512, b"\x00")
    h += IMAGE_ID.ljust(32, b"\x00")
    h += EXTRA_CMDLINE.ljust(1024, b"\x00")
    header = bytearray(pad(bytes(h), PAGE_SIZE))
    # Stock OEM reserved bytes at 0x66c/0x66d (bootloader private tag);
    # reproduce byte-for-byte from the original boot.bin.
    header[0x66C] = 0x70
    header[0x66D] = 0x06
    header = bytes(header)

    with open(args.out, "wb") as f:
        f.write(header)
        f.write(kernel_payload)

    print("wrote %s (%d bytes)" % (args.out, len(header) + len(kernel_payload)))
    print("  kernel_size(field) = %d (gzip(%d) + dtb(%d))" %
          (kernel_size, len(kernel), len(dtb)))
    print("  kernel payload     = %d (page aligned)" % len(kernel_payload))
    print("  page_size          = %d, header_ver = %d" % (PAGE_SIZE, HEADER_VERSION))


if __name__ == "__main__":
    main()
