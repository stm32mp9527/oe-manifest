#!/bin/sh
# Recreate the manifest-repo skill links and the OpenCode global links.
# Idempotent: safe to run after every repo sync.
set -eu
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)   # .repo/manifests/agents
MANIFESTS=$(CDPATH= cd -- "$HERE/.." && pwd)         # .repo/manifests
AGENTS="$HERE"
cd "$MANIFESTS"

mkdir -p "$AGENTS/skills_core/shuhe-ostl-deploy" \
         "$AGENTS/skills_app/shuhe-ostl-app" \
         "$AGENTS/skills_mp2/shuhe-ostl-mp2"

# Versioned entry stubs.
ln -sfn ../../../skill/SKILL.md      "$AGENTS/skills_core/shuhe-ostl-deploy/SKILL.md"
ln -sfn ../../../skill/README.md     "$AGENTS/skills_core/shuhe-ostl-deploy/README.md"
ln -sfn ../../../skill-app/SKILL.md  "$AGENTS/skills_app/shuhe-ostl-app/SKILL.md"
ln -sfn ../../../skill-app/README.md "$AGENTS/skills_app/shuhe-ostl-app/README.md"
ln -sfn ../../../skill-mp2/SKILL.md  "$AGENTS/skills_mp2/shuhe-ostl-mp2/SKILL.md"
ln -sfn ../../../skill-mp2/README.md "$AGENTS/skills_mp2/shuhe-ostl-mp2/README.md"

# Full manuals live in the layers.
for f in MULTIBOARD_MAP.md CUSTOM_MAP.md HARDWARE_MAP.md ROLLBACK.md CUSTOMER_PROMPT.md; do
  ln -sfn "../../../../../layers/meta-st/meta-st-stm32mp/docs/shuhe-skill/$f" \
    "$AGENTS/skills_core/shuhe-ostl-deploy/$f"
done
ln -sfn "../../../../../layers/meta-st/meta-st-stm32mp/docs/shuhe-skill/templates" \
  "$AGENTS/skills_core/shuhe-ostl-deploy/templates"
for f in APP_MAP.md CUSTOMER_PROMPT.md DOCKER_VM.md TEST_RESULTS.md; do
  ln -sfn "../../../../../layers/meta-st/meta-st-openstlinux/docs/shuhe-skill-app/$f" \
    "$AGENTS/skills_app/shuhe-ostl-app/$f"
done
ln -sfn "../../../../../layers/meta-st/meta-st-openstlinux/docs/shuhe-skill-app/templates" \
  "$AGENTS/skills_app/shuhe-ostl-app/templates"
for f in HARDWARE_MAP.md CUSTOM_MAP.md ROLLBACK.md; do
  ln -sfn "../../../../../layers/meta-st/meta-st-stm32mp/docs/shuhe-skill-mp2/$f" \
    "$AGENTS/skills_mp2/shuhe-ostl-mp2/$f"
done

# Global agent discovery (one real directory per skill).
if [ -d "$HOME/.config/opencode/skills" ]; then
  S="$HOME/.config/opencode/skills"
  B="$HOME/.config/opencode/skill-backups"
  mkdir -p "$B"
  for x in shuhe-ostl-deploy shuhe-ostl-app shuhe-ostl-mp2; do
    [ -e "$S/$x" ] && [ ! -L "$S/$x" ] && mv "$S/$x" "$B/$x.bak-$(date +%Y%m%d-%H%M%S)"
    case "$x" in
      shuhe-ostl-deploy) target="$AGENTS/skills_core/shuhe-ostl-deploy" ;;
      shuhe-ostl-app)    target="$AGENTS/skills_app/shuhe-ostl-app" ;;
      shuhe-ostl-mp2)    target="$AGENTS/skills_mp2/shuhe-ostl-mp2" ;;
    esac
    ln -sfn "$target" "$S/$x"
  done
fi

echo "skills linked under $AGENTS"
