#!/usr/bin/env bash
set -euo pipefail
source "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/env.sh"
if [ -x "$DOTNET_ROOT/dotnet" ] && "$DOTNET_ROOT/dotnet" --list-sdks 2>/dev/null | grep -q '^10\.'; then
  echo "[ok] .NET 10 SDK: $DOTNET_ROOT/dotnet ($("$DOTNET_ROOT/dotnet" --version))"
  exit 0
fi
echo "[..] installing .NET 10 SDK into $DOTNET_ROOT"
mkdir -p "$DOTNET_ROOT"
TMP_INSTALL="$(mktemp "${TMPDIR:-/tmp}/dotnet-install.XXXXXX.sh")"
trap 'rm -f "$TMP_INSTALL"' EXIT
curl -fsSL https://dot.net/v1/dotnet-install.sh -o "$TMP_INSTALL"
bash "$TMP_INSTALL" --channel 10.0 --install-dir "$DOTNET_ROOT" --no-path
"$DOTNET_ROOT/dotnet" --list-sdks
