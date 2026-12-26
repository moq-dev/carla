# [M] Pin builder apt snapshot, fix compile.sh stage rebuild/invalidation bugs, and test build/compile offline

## Goal

Rebuilding CARLA after an interrupted stage update resumes instead of wiping
`$carla/Build` on every retry, changes to `builder.Containerfile` or build
scripts properly invalidate dependent stages, `builder.Containerfile` installs
a reproducible pinned Ubuntu 22.04 apt snapshot, container build errors land in
the build log, and `compile.sh` / `build.sh` stage and cache logic are tested
offline in `just ci`.

## Plan

- **Fix `stage()` wipe-loop on interrupted rebuilds (`compile.sh:29-46, 128-140`)**:
  - When a stage's key changes or `FORCE_CARLA=1` is set, `stage()` sets
    `rebuild=rebuilding` and writes `"rebuilding $key"` to `$stamp`
    (`compile.sh:39-43`). If `"$run"` fails partway (for example a transient
    network error during `carla_dependencies` -> `Setup.sh`), the next retry
    reads `last="rebuilding $key"`, which still fails
    `[[ "$last" != "started $key" ]]` at line 39 — triggering `rebuild=rebuilding`
    again and wiping `$carla/Build`, `CarlaDependencies`, and
    `PythonAPI/carla/dependencies` on every retry instead of resuming.
  - Fix by giving `stage()` an explicit clean step (or writing `"started $key"`
    to `$stamp` immediately after the clean wipe finishes and before running the
    resumable work), so an interrupted rebuild cleans once and resumes on retry.
- **Fix stage invalidation and `--force-carla` completeness (`compile.sh:57-70, 128-169`, `build.sh:74-80, 118-138`)**:
  - `build.sh:77` hashes `builder.Containerfile` into `carla_inputs`, so editing
    `builder.Containerfile` re-invokes `compile.sh`, but none of `compile.sh`'s
    `stage()` keys include `/src/builder.Containerfile` (or the builder image
    digest). Pass the builder input hash into `compile.sh` and include it in
    `carla_dependencies`, `libcarla`, and `osm2odr_and_streetmap` stage keys so
    toolchain updates actually rebuild those stages.
  - Include `Util/BuildTools/BuildOSM2ODR.sh` and `Util/BuildTools/BuildUE4Plugins.sh`
    hashes in `osm2odr_and_streetmap`'s stage key, and clean stale LibCarla /
    OSM2ODR build outputs when `$rebuild` is set.
  - When `FORCE_CARLA=1` is set, pass `-Clean` (or clear `Unreal/CarlaUE4/Intermediate`
    and `Plugins/Carla/Intermediate`) before running UE4 `Build.sh` so
    `--force-carla` does not reuse stale UBT makefiles or object files.
  - Persist `GitDependencies.sh`'s download cache outside the engine checkout
    (`--cache=/work/ue4-gitdeps`) and enable bounded retries on upstream
    downloads (`--max-retries` where supported / `curl --retry --fail` in
    `edit_setup`) so transient CDN/SourceForge errors do not leave truncated
    tarballs in `$carla/Build` or force re-downloading ~10 GB on an engine rev
    bump.
  - Stop discarding `podman build` output with `-q ... >/dev/null` in
    `build.sh:119, 136`: append both builder and runtime `podman build` logs to
    `"$log"` (keeping stdout clean for the final printed tag) so apt, pull, or
    disk-full failures are captured in `$work/logs/`.
- **Pin `builder.Containerfile` apt snapshot & harden `ninja` wrapper (`builder.Containerfile`)**:
  - Pin Ubuntu 22.04 apt sources in `builder.Containerfile` to an explicit
    `snapshot.ubuntu.com` timestamp (with `Acquire::Check-Valid-Until "false"`
    and `Acquire::Retries "3"`) instead of floating live `jammy`/`jammy-updates`
    mirrors, so builds on fresh machines or after cache prune install identical
    `cmake`, `g++-12`, `python3`, `libvulkan1`, and `ninja-build` packages.
  - In `/usr/local/bin/ninja` (`builder.Containerfile:15`), ensure `NINJA_JOBS`
    is validated as a positive integer and place `-j "${NINJA_JOBS:?}"` *after*
    `"$@"` (or strip caller `-j` flags) so a sub-script passing bare `-j`
    cannot silently bypass the host memory-sized concurrency cap.
- **Add offline tests for `compile.sh` and `build.sh` (`compile.test.sh`, `build.test.sh`, `justfile`, `.github/workflows/check.yml`)**:
  - Test `stage()` directly in a throwaway git repo: up-to-date skip, clean-once
    on key change, **resume without re-wiping** after a simulated mid-stage
    failure, `FORCE_CARLA=1` rebuild, and invalidation on `builder.Containerfile`
    change.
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
