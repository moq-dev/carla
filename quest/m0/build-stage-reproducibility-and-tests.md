# [M] Pin builder apt snapshot, fix compile.sh stage rebuild/invalidation bugs, and test build/compile offline

## Goal

Rebuilding CARLA after an interrupted stage update resumes instead of wiping
`$carla/Build` on every retry, changes to `builder.Containerfile` properly
invalidate dependent stages, `builder.Containerfile` installs a reproducible
pinned Ubuntu 22.04 apt snapshot, container build errors land in the build log,
and `compile.sh` / `build.sh` stage and cache logic are tested offline in
`just ci`.

## Plan

- **Fix `stage()` wipe-loop on interrupted rebuilds (`compile.sh:28-46, 126-139`)**:
  - When a stage's key changes or `FORCE_CARLA=1` is set, `stage()` sets
    `rebuild=rebuilding` and writes `"rebuilding $key"` to `$stamp`
    (`compile.sh:38-43`). If `"$run"` fails partway (for example a transient
    network error during `carla_dependencies` -> `Setup.sh`), the next retry
    reads `last="rebuilding $key"`, which still fails
    `[[ "$last" != "started $key" ]]` at `compile.sh:38` — triggering
    `rebuild=rebuilding` again and wiping `$carla/Build`, `CarlaDependencies`,
    and `PythonAPI/carla/dependencies` on every retry instead of resuming.
  - Fix by giving `stage()` an explicit clean step (or writing `"started $key"`
    to `$stamp` immediately after the clean wipe finishes and before running the
    resumable work), so an interrupted rebuild cleans once and resumes on retry.
- **Fix stage invalidation and `--force-carla` completeness (`compile.sh:57-70, 126-170`, `build.sh:81, 121, 137`)**:
  - `build.sh:81` hashes `builder.Containerfile` into `carla_inputs`, so editing
    `builder.Containerfile` re-invokes `compile.sh`, but none of `compile.sh`'s
    `stage()` keys include `/src/builder.Containerfile` (or the builder image
    digest). Include the builder input hash in `carla_dependencies`, `libcarla`,
    and `osm2odr_and_streetmap` stage keys so toolchain updates actually rebuild
    those stages, and clean stale LibCarla / OSM2ODR build outputs when
    `$rebuild` is set.
  - When `FORCE_CARLA=1` is set, pass `-Clean` (or clear
    `Unreal/CarlaUE4/Intermediate` and `Plugins/Carla/Intermediate`) before
    running UE4 `Build.sh` (`compile.sh:168-169`) so `--force-carla` does not
    reuse stale UBT makefiles or object files.
  - Harden upstream download error handling in `compile.sh` (`edit_setup` /
    `GitDependencies.sh` retries where supported) so transient CDN/SourceForge
    errors fail loud instead of leaving truncated tarballs in `$carla/Build`.
  - Stop discarding `podman build` output with `-q ... >/dev/null` at
    `build.sh:121` and `build.sh:137`: append both builder and runtime
    `podman build` logs to `"$log"` (keeping stdout clean for the final printed
    tag) so apt, pull, or disk-full failures are captured in `$work/logs/`.
- **Pin `builder.Containerfile` apt snapshot & harden `ninja` wrapper (`builder.Containerfile`)**:
  - Pin Ubuntu 22.04 apt sources in `builder.Containerfile` to an explicit
    `http://snapshot.ubuntu.com/ubuntu/<timestamp>` snapshot (chosen over
    pinning individual `.deb` versions, which vanish from live mirrors on
    security updates, and over hosting a separate builder image registry).
    Use plain `http://` because stock `ubuntu:22.04` does not include
    `ca-certificates` yet and apt verifies every package against Ubuntu's GPG
    keys in `ubuntu-keyring`, with `Acquire::Check-Valid-Until "false"` and
    `Acquire::Retries "3"`.
  - In `/usr/local/bin/ninja` (`builder.Containerfile:15`), keep
    `-j "${NINJA_JOBS:?}"` **before** `"$@"` (never after, which would break
    `ninja -t restat build.ninja` where ninja forwards trailing args to the
    tool), validate `NINJA_JOBS` is a positive integer, and if stripping caller
    `-j` flags is needed, stop option parsing at `-t` or `--`.
- **Add offline tests for `compile.sh` and `build.sh` (`compile.test.sh`, `build.test.sh`, `justfile`, `.github/workflows/check.yml`)**:
  - Extract `stage()` (and any shared helper) into a sourced file so
    `compile.test.sh` can test it directly without running the whole build, and
    **add that extracted helper file to `build.sh:81`'s `carla_inputs` `find`
    list** so future edits to `stage()` invalidate `carla_stamp`.
  - Test `stage()` in a throwaway git repo: up-to-date skip, clean-once on key
    change, **resume without re-wiping** after a simulated mid-stage failure,
    `FORCE_CARLA=1` rebuild, and invalidation on `builder.Containerfile` change.
  - Test the `ninja` wrapper offline (including `ninja -t restat build.ninja`
    so tool invocations stay intact).
  - Test `build.sh` with stub `podman`/`git` binaries: `carla_bridge.h` mismatch
    refusal, `--bridge-only` hit/miss, `--force-carla`, `flock` concurrent-build
    refusal, `podman build` failure logging into `$work/logs/`, and stdout
    containing only the final tag.
  - Wire the new test scripts into `justfile` (`just ci`) and
    `.github/workflows/check.yml`.

Public API: none. C ABI / wire: unchanged.

## Related

- [Lock down C ABI layout assertions and post-build runtime image smoke check](/quest/m0/bridge-abi-layout-and-runtime-smoke-check.md) - runs the runtime container ABI check inside `build.sh`
- [Fix preflight disk/bridge-only/engine-rev checks, checkout recovery, and limits bounds](/quest/m1/preflight-checkout-and-limits-hardening.md) - fixes host preflight and checkout edge cases around `build.sh`
