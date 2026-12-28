#!/usr/bin/env bash
# Rebuild the small UI subset font from files/fonts-src/NotoSansSC-Regular.otf.
# The board only has 256MB RAM; loading the full 8.1MB CJK font once per font-size
# manager 11 times exhausts memory and thrashes the eMMC. The subset keeps every
# character currently used by the C# sources (ASCII + UI Chinese strings).
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
APP_ROOT="$(cd "$HERE/.." && pwd)"
FILES="$APP_ROOT/meta-lvglsharp/recipes-apps/lvglsharp-demo/files"
SRC="$FILES/fonts-src/NotoSansSC-Regular.otf"
DST="$FILES/app/assets/fonts/NotoSansSC-Regular.otf"
[ -f "$SRC" ] || { echo "missing source font: $SRC" >&2; exit 1; }
command -v pyftsubset >/dev/null 2>&1 || { echo "pyftsubset not found; install python3-fonttools" >&2; exit 1; }
CHARS="$(python3 - "$FILES/app" <<'PY'
import pathlib, sys
chars = {chr(c) for c in range(0x20, 0x7f)}
for p in pathlib.Path(sys.argv[1]).rglob('*.cs'):
    for ch in p.read_text(encoding='utf-8'):
        if ord(ch) >= 0x20:
            chars.add(ch)
print(''.join(sorted(chars)))
PY
)"
pyftsubset "$SRC" --output-file="$DST" --text="$CHARS" --layout-features='*' --no-hinting
ls -l "$DST"
