#!/bin/sh
# Register every skill under agents/skills_*/* into the user's agent skill directory.
# Idempotent; safe to run after every repo sync.
# Optional: SKILL_TARGET_DIRS="/path/a /path/b" to override target directories.
set -eu
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)   # .repo/manifests/agents
AGENTS="$HERE"

if [ -n "${SKILL_TARGET_DIRS:-}" ]; then
  TARGET_DIRS="$SKILL_TARGET_DIRS"
else
  TARGET_DIRS="$HOME/.config/opencode/skills $HOME/.claude/skills $HOME/.openclaw/skills"
fi

for S in $TARGET_DIRS; do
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
  echo "[ok] skills registered in $S"
done
echo "skills registered from $AGENTS"
