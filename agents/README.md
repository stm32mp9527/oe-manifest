# Agent Skills — single entry

All project skills are exposed from this directory:

    <repo>/.repo/manifests/agents/

This directory is part of the **manifest repo** (`oe-manifest`, branch
`shuhe-dev`), so `repo init` / `repo sync` delivers it to every checkout.

| Category | Skill | Entry |
|---|---|---|
| Core OpenSTLinux / MP13 | shuhe-ostl-deploy | `skills_core/shuhe-ostl-deploy/` |
| Application development | shuhe-ostl-app | `skills_app/shuhe-ostl-app/` |
| STM32MP2 | shuhe-ostl-mp2 | `skills_mp2/shuhe-ostl-mp2/` |

The `SKILL.md` / `README.md` files are symlinks to the versioned stubs in
`.repo/manifests/skill*`.  The full manuals stay in the layers and are linked
here for convenience.  Do not copy the manuals into this directory.

Start with:

1. `skills_core/shuhe-ostl-deploy/SKILL.md`
2. `skills_core/shuhe-ostl-deploy/MULTIBOARD_MAP.md`
3. `for-dev.md` (distributed with this project) for environment, build and flash

After a fresh sync, recreate the links (idempotent):

    cd <repo>
    sh .repo/manifests/agents/setup.sh

It also points `~/.config/opencode/skills/shuhe-ostl-*` at this directory.
