#!/usr/bin/env bash
set -euo pipefail
source "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/env.sh"
if [ -x "$DOTNET_ROOT/dotnet" ] && "$DOTNET_ROOT/dotnet" --list-sdks 2>/dev/null | grep -q '^10\.'; then
  echo "[ok] .NET 10 SDK: $DOTNET_ROOT/dotnet ($("$DOTNET_ROOT/dotnet" --version))"
  exit 0
fi
if SYS_DOTNET="$(command -v dotnet 2>/dev/null)" && [ -n "$SYS_DOTNET" ] && "$SYS_DOTNET" --list-sdks 2>/dev/null | grep -q '^10\.'; then
  echo "[ok] system .NET 10 SDK found: $SYS_DOTNET ($("$SYS_DOTNET" --version)); build.sh will use it"
  exit 0
fi
echo "[..] installing .NET 10 SDK into $DOTNET_ROOT"
mkdir -p "$DOTNET_ROOT"
TMP_INSTALL="$(mktemp "${TMPDIR:-/tmp}/dotnet-install.XXXXXX.sh")"
trap 'rm -f "$TMP_INSTALL"' EXIT
if command -v curl >/dev/null 2>&1; then
  curl -fsSL https://dot.net/v1/dotnet-install.sh -o "$TMP_INSTALL"
elif command -v wget >/dev/null 2>&1; then
  wget -qO "$TMP_INSTALL" https://dot.net/v1/dotnet-install.sh
else
  echo "ERROR: need curl or wget to download .NET SDK installer (or preinstall .NET 10 SDK and set DOTNET_ROOT)" >&2
  exit 1
fi
bash "$TMP_INSTALL" --channel 10.0 --install-dir "$DOTNET_ROOT" --no-path
"$DOTNET_ROOT/dotnet" --list-sdks
