# [S] Fix compile.sh stage wipe-loop, invalidation, and build logging

## Goal

An interrupted `compile.sh` rebuild resumes instead of wiping `$carla/Build` on
every retry, `builder.Containerfile` edits invalidate dependent CARLA stages,
`--force-carla` clears stale Unreal intermediates, `podman build` errors land in
`$work/logs/`, and `stage()` resume/invalidation semantics are tested offline in
`just ci`.

## Plan

- **Fix `stage()` wipe-loop on interrupted rebuilds (`compile.sh:28-46, 126-139`, `build.sh:113-131`)**:
  - When a stage's key changes or `FORCE_CARLA=1` is set, `stage()` currently
    writes `"rebuilding $key"` to `$stamp`. If `"$run"` fails partway (for
    example a transient download error in `Setup.sh`), the next retry sees
    `last="rebuilding $key"`, which still fails `[[ "$last" != "started $key" ]]`
    and wipes `$carla/Build`, `CarlaDependencies`, and
    `PythonAPI/carla/dependencies` from scratch on every retry.
  - Fix by having `stage()` write `"rebuilding $key"` and invoke an optional
    `"${run}_clean"` hook (checked via `declare -F "${run}_clean" >/dev/null`)
    when rebuilding, then write `"started $key"` to `$stamp` **before** calling
    `"$run"`, removing the `$rebuild` global. Move `carla_dependencies`'s
    `rm -f`/`rm -rf` wipe — plus `"$project/Intermediate"` and
    `"$project"/Plugins/*/Intermediate` (covering `Carla` and `StreetMap` added
    by `BuildUE4Plugins.sh`) — into `carla_dependencies_clean()` so a rebuild or
    `--force-carla` cleans all stale dependencies and Unreal intermediates once
    before writing `"started $key"` and resumes cleanly on retry (not UE4
    `Build.sh -Clean`, which cleans and exits without building).
  - In `build.sh`, remove `"$carla_stamp"` right before starting the CARLA
    compile branch (`build.sh:113`) so an interrupted `--force-carla` run cannot
    leave the previous build's `$carla_stamp` behind: a plain retry
    (`./build.sh <moq>`) then re-enters `compile.sh`, resumes from the
    `"started $key"` stamps, and compiles Unreal cleanly without reusing stale
    objects or tagging the old executable.
- **Fix stage invalidation and `podman build` logging (`compile.sh:126-140`, `build.sh:78-83, 121, 137`)**:
  - Include `"$(sha256sum </src/builder.Containerfile)"` in `compile.sh`'s
    `dependencies` array so editing `builder.Containerfile` (which `build.sh:81`
    already hashes into `carla_inputs`) invalidates `carla_dependencies`,
    `libcarla`, and `osm2odr_and_streetmap` and runs `carla_dependencies_clean()`
    to wipe stale outputs in `$carla/Build` and Unreal `Intermediate` dirs.
  - At `build.sh:121` and `build.sh:137`, drop `-q` and `>/dev/null` from both
    `podman build` calls and pipe `9>&- 2>&1 | tee -a "$log" >&2` (matching the
    existing `podman run` lines) so build failures are captured in `$work/logs/`
    without holding the workspace flock while stdout prints only the final image
    tag.
- **Scope boundary (intentional non-goals)**:
  - Keep `builder.Containerfile` on stock Ubuntu 22.04 apt mirrors behind its
    digest-pinned `ubuntu:22.04@sha256:...` base image; do not pin
    `http://snapshot.ubuntu.com` (slow, flaky, plain HTTP with
    `Check-Valid-Until "false"`, and overkill for a demo builder whose clang 10
    SDK comes from UE4).
  - Do not patch retries into upstream `Setup.sh`/`GitDependencies.sh`, harden
    the 2-line `/usr/local/bin/ninja` wrapper, or build a mocked-`podman`
    `build.test.sh` harness.
- **Offline `stage()` test (`compile.test.sh`, `justfile`, `.github/workflows/check.yml`)**:
  - Extract `stage()` into a small sourced helper file (and add that file to
    `build.sh:81`'s `carla_inputs` `find` list so edits to `stage()` invalidate
    `carla_stamp`).
  - Add `compile.test.sh` covering: up-to-date skip, key-change clean-once,
    resume without re-wiping after a simulated mid-stage failure, and
    `FORCE_CARLA=1` clean + rebuild. Wire it into `justfile` (`just ci`) and
    `.github/workflows/check.yml`.

Public API: none. C ABI / wire: unchanged.

## Related

- [Fix preflight bridge-only/engine-rev checks and limits override bounds](/quest/m1/preflight-checkout-and-limits-hardening.md) - fixes `preflight.sh` and `limits.sh` around `build.sh`
- [Replace scripted CARLA mutations with a declarative build-config patch](/quest/m1/declarative-carla-build-patch.md) - also edits `compile.sh`
