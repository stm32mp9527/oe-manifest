#!/usr/bin/env bash
# Capture the board's /dev/fb0 to a PNG on the build host for visual verification.
# Usage: capture.sh [out.png]   (default /tmp/opencode/fb0.png)
set -euo pipefail
source "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/env.sh"
OUT="${1:-/tmp/opencode/fb0.png}"
read -r W H <<< "$(ssh $SSH_OPTS "$BOARD_HOST" 'cat /sys/class/graphics/fb0/virtual_size' | tr -d '\r' | tr ',' ' ')"
STRIDE="$(ssh $SSH_OPTS "$BOARD_HOST" 'cat /sys/class/graphics/fb0/stride' | tr -d '\r\n ')"
BPP="$(ssh $SSH_OPTS "$BOARD_HOST" 'cat /sys/class/graphics/fb0/bits_per_pixel' | tr -d '\r\n ')"
RAW="${OUT}.raw"
ssh $SSH_OPTS "$BOARD_HOST" "dd if=/dev/fb0 bs=$STRIDE count=$H 2>/dev/null" > "$RAW"
python3 - "$RAW" "$OUT" "$W" "$H" "$STRIDE" "$BPP" <<'PY'
import struct, sys
raw, out, w, h, stride, bpp = sys.argv[1], sys.argv[2], int(sys.argv[3]), int(sys.argv[4]), int(sys.argv[5]), int(sys.argv[6])
data = open(raw, 'rb').read()
try:
    from PIL import Image
    im = Image.new('RGB', (w, h))
    px = []
    if bpp == 16:
        for y in range(h):
            row = data[y*stride:y*stride+w*2]
            for x in range(w):
                v = struct.unpack_from('<H', row, x*2)[0]
                px.append((((v >> 11) & 0x1f) * 255 // 31, ((v >> 5) & 0x3f) * 255 // 63, (v & 0x1f) * 255 // 31))
    elif bpp == 32:
        for y in range(h):
            row = data[y*stride:y*stride+w*4]
            for x in range(w):
                b, g, r, _ = struct.unpack_from('BBBB', row, x*4)
                px.append((r, g, b))
    else:
        raise SystemExit(f'unsupported bpp {bpp}')
    im.putdata(px)
    im.save(out)
    print(f'captured {w}x{h} {bpp}bpp -> {out} ({len(im.getcolors(maxcolors=1000000) or [])} colors)')
except ImportError:
    raise SystemExit('python3 PIL/Pillow is required to convert raw RGB565 to PNG')
PY
rm -f "$RAW"
