#!/usr/bin/env bash
# Usage:
#   run-all.sh [build] [--image]   bootstrap + install-layer + build (default; safe inside build container)
#   run-all.sh all                 build, then deploy + reboot verify (run on a host that can ssh the board)
#   run-all.sh deploy [deb]        deploy an already-built deb
#   run-all.sh verify              verify without reboot
set -euo pipefail
D="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
source "$D/env.sh"
MODE="${1:-build}"
case "$MODE" in
  build)
    shift || true
    "$D/bootstrap-dotnet.sh"
    "$D/install-layer.sh"
    "$D/build.sh" "$@"
    echo "[ok] build finished. Next: on a machine that can ssh $BOARD_HOST, run:"
    echo "     $D/deploy.sh && $D/verify.sh --reboot && $D/capture.sh ./fb0.png"
    ;;
  all)
    shift || true
    "$D/bootstrap-dotnet.sh"
    "$D/install-layer.sh"
    "$D/build.sh" "$@"
    "$D/deploy.sh"
    "$D/verify.sh" --reboot
    ;;
  deploy)
    shift || true
    "$D/deploy.sh" "$@"
    ;;
  verify)
    shift || true
    "$D/verify.sh" "$@"
    ;;
  *)
    echo "Usage: $0 [build [--image] | all | deploy [deb] | verify [--reboot]]" >&2
    exit 2
    ;;
esac
