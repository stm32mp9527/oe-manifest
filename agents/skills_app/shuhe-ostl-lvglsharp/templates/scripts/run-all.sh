#!/usr/bin/env bash
set -euo pipefail
D="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
"$D/bootstrap-dotnet.sh"
"$D/install-layer.sh"
"$D/build.sh" "$@"
"$D/deploy.sh"
"$D/verify.sh" --reboot
