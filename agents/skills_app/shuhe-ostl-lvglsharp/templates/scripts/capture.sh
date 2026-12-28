#!/usr/bin/env bash
# Capture the board's /dev/fb0 to a PNG on the build host for visual verification.
# Usage: capture.sh [out.png]   (default ./fb0.png)
set -euo pipefail
source "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/env.sh"
require_board_host
OUT="${1:-./fb0.png}"
read -r W H <<< "$(ssh $SSH_OPTS "$BOARD_HOST" 'cat /sys/class/graphics/fb0/virtual_size' | tr -d '\r' | tr ',' ' ')"
STRIDE="$(ssh $SSH_OPTS "$BOARD_HOST" 'cat /sys/class/graphics/fb0/stride' | tr -d '\r\n ')"
BPP="$(ssh $SSH_OPTS "$BOARD_HOST" 'cat /sys/class/graphics/fb0/bits_per_pixel' | tr -d '\r\n ')"
RAW="${OUT}.raw"
ssh $SSH_OPTS "$BOARD_HOST" "dd if=/dev/fb0 bs=$STRIDE count=$H 2>/dev/null" > "$RAW"
python3 - "$RAW" "$OUT" "$W" "$H" "$STRIDE" "$BPP" <<'PY'
import struct, sys, zlib

raw, out, w, h, stride, bpp = sys.argv[1], sys.argv[2], int(sys.argv[3]), int(sys.argv[4]), int(sys.argv[5]), int(sys.argv[6])
data = open(raw, 'rb').read()
rows = []
colors = set()

if bpp == 16:
    for y in range(h):
        row = data[y*stride:y*stride+w*2]
        out_row = bytearray(w*3)
        for x in range(w):
            v = struct.unpack_from('<H', row, x*2)[0]
            r = ((v >> 11) & 0x1f) * 255 // 31
            g = ((v >> 5) & 0x3f) * 255 // 63
            b = (v & 0x1f) * 255 // 31
            out_row[x*3:x*3+3] = bytes((r, g, b))
            colors.add((r, g, b))
        rows.append(b'\x00' + bytes(out_row))
elif bpp == 32:
    for y in range(h):
        row = data[y*stride:y*stride+w*4]
        out_row = bytearray(w*3)
        for x in range(w):
            b, g, r = struct.unpack_from('BBB', row, x*4)
            out_row[x*3:x*3+3] = bytes((r, g, b))
            colors.add((r, g, b))
        rows.append(b'\x00' + bytes(out_row))
else:
    raise SystemExit(f'unsupported bpp {bpp}')

def chunk(typ, payload):
    return struct.pack('>I', len(payload)) + typ + payload + struct.pack('>I', zlib.crc32(typ + payload) & 0xffffffff)

png = b'\x89PNG\r\n\x1a\n'
png += chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0))
png += chunk(b'IDAT', zlib.compress(b''.join(rows), 6))
png += chunk(b'IEND', b'')
with open(out, 'wb') as f:
    f.write(png)
print(f'captured {w}x{h} {bpp}bpp -> {out} ({len(colors)} colors)')
PY
rm -f "$RAW"
