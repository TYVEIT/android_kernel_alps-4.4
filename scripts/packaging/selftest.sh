#!/bin/sh
# Round-trip check: feeding the stock kernel back into the packer must
# reproduce the stock template byte-for-byte. Catches header-layout
# regressions (header_size / recovery_dtbo fields) before they ship.
set -e
T=scripts/packaging/boot_template.img
python3 - "$T" <<'PY'
import struct, sys, zlib
raw = open(sys.argv[1], "rb").read()
ks = struct.unpack_from("<I", raw, 8)[0]
region = raw[0x800:0x800 + ks]
d = zlib.decompressobj(31)
d.decompress(region)
d.flush()
open("/tmp/.stock_Image.gz", "wb").write(region[:len(region) - len(d.unused_data)])
PY
python3 scripts/packaging/pack_from_template.py \
    --template "$T" --kernel /tmp/.stock_Image.gz --out /tmp/.repack.img >/dev/null
if cmp -s /tmp/.repack.img "$T"; then
    echo "selftest: packer reproduces the stock template exactly"
else
    echo "selftest: FAILED - packer output differs from template" >&2
    cmp -l /tmp/.repack.img "$T" | head -5 >&2
    exit 1
fi

# Recovery template round-trip (checks recovery_dtbo_offset handling too).
TR=scripts/packaging/recovery_template.img
python3 - "$TR" <<'PY'
import struct, sys, zlib
raw = open(sys.argv[1], "rb").read()
ks = struct.unpack_from("<I", raw, 8)[0]
region = raw[0x800:0x800 + ks]
d = zlib.decompressobj(31)
d.decompress(region)
d.flush()
open("/tmp/.stock_Image.gz", "wb").write(region[:len(region) - len(d.unused_data)])
PY
python3 scripts/packaging/pack_from_template.py \
    --template "$TR" --kernel /tmp/.stock_Image.gz --out /tmp/.repack_rec.img >/dev/null
if cmp -s /tmp/.repack_rec.img "$TR"; then
    echo "selftest: packer reproduces the stock recovery template exactly"
else
    echo "selftest: FAILED - recovery repack differs from template" >&2
    cmp -l /tmp/.repack_rec.img "$TR" | head -5 >&2
    exit 1
fi
