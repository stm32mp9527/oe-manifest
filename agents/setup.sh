#!/bin/sh
# Register every skill under agents/skills_*/* into the user's agent skill directory.
# Idempotent; safe to run after every repo sync.
set -eu
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)   # .repo/manifests/agents
AGENTS="$HERE"

# Ensure per-skill directories exist (real files live inside agents/).
mkdir -p "$AGENTS/skills_core/shuhe-ostl-deploy" \
         "$AGENTS/skills_core/shuhe-ostl-build" \
         "$AGENTS/skills_core/shuhe-gk-mp135-fastboot" \
         "$AGENTS/skills_app/shuhe-ostl-app" \
         "$AGENTS/skills_app/shuhe-ostl-lvglsharp" \
         "$AGENTS/skills_mp2/shuhe-ostl-mp2"

# Global agent discovery (one symlink per skill directory).
for S in "$HOME/.config/opencode/skills" "$HOME/.claude/skills"; do
  [ -d "$(dirname "$S")" ] || continue
  mkdir -p "$S"
  B="$(dirname "$S")/skill-backups"
  mkdir -p "$B"
  for d in "$AGENTS"/skills_core/*/ "$AGENTS"/skills_app/*/ "$AGENTS"/skills_mp2/*/; do
    [ -f "$d/SKILL.md" ] || continue
    name=$(basename "$d")
    if [ -e "$S/$name" ] && [ ! -L "$S/$name" ]; then
      mv "$S/$name" "$B/$name.bak-$(date +%Y%m%d-%H%M%S)"
    fi
    ln -sfn "$d" "$S/$name"
  done
done

echo "skills registered from $AGENTS"
