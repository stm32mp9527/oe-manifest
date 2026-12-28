#!/bin/sh
# Offline, deterministic .NET publish helper used by the Yocto recipe.
# Usage: publish-dotnet.sh <src-dir> <out-dir> <nuget-feed> <rid>
set -eu
SRC="${1:?src dir}"; OUT="${2:?out dir}"; FEED="${3:?nuget feed}"; RID="${4:-linux-arm}"
DOTNET_BIN="${DOTNET:-dotnet}"
export DOTNET_CLI_TELEMETRY_OPTOUT=1
export DOTNET_SKIP_FIRST_TIME_EXPERIENCE=1
export DOTNET_NOLOGO=1
export DOTNET_CLI_HOME="${DOTNET_CLI_HOME:-$OUT/.dotnet-home}"
export NUGET_PACKAGES="${NUGET_PACKAGES:-$OUT/.nuget-packages}"
mkdir -p "$OUT" "$DOTNET_CLI_HOME" "$NUGET_PACKAGES"
CFG="$OUT/.nuget-offline.config"
cat > "$CFG" <<EOF2
<?xml version="1.0" encoding="utf-8"?>
<configuration>
  <packageSources>
    <clear />
    <add key="local-offline" value="$FEED" />
  </packageSources>
</configuration>
EOF2
rm -f "$OUT"/LvglSharpDemo.csproj.nuget.* 2>/dev/null || true
"$DOTNET_BIN" restore "$SRC/LvglSharpDemo.csproj" \
  --configfile "$CFG" -r "$RID" -p:PublishReadyToRun=true
"$DOTNET_BIN" publish "$SRC/LvglSharpDemo.csproj" -c Release -r "$RID" \
  --self-contained true --no-restore -p:PublishReadyToRun=true \
  -p:DebugType=none -p:DebugSymbols=false -o "$OUT/app"
rm -rf "$OUT/.dotnet-home" "$OUT/.nuget-packages" "$OUT/.nuget-offline.config" 2>/dev/null || true
