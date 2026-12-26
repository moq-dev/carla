# [S] Fix preflight disk/bridge-only/engine-rev checks, checkout recovery, and limits bounds

## Goal

`preflight.sh`, `checkout.sh`, `sources.sh`, and `limits.sh` avoid false
failures on bridge-only rebuilds, avoid false passes on `engine_rev` bumps or
low-disk `--force-carla` runs, recover cleanly from an interrupted in-place
checkout move, refuse hand-edits to scripted files, and reject zero/nonsense
`BUILD_MEMORY` or job overrides.

## Plan

- **Mode- and rev-aware `preflight.sh` (`preflight.sh`, `build.sh:91-95`)**:
  - Pass whether CARLA needs compiling and the pinned `$engine_rev` from
    `build.sh` into `preflight.sh`.
  - When CARLA is cached and skipped (`compile_carla` empty / `--bridge-only`),
    require only `podman` (skipping `git`, `git-lfs`, `gh`, and the Epic
    `ls-remote` probe) and check only the disk space needed for the bridge build
    and runtime overlay.
  - When CARLA will compile, run the Epic `ls-remote` check whenever
    `$work/engine` is missing **or** its `HEAD` differs from `$engine_rev`
    (fixing the current `[[ ! -e "$work/engine" ]]` check at `preflight.sh:21`,
    which skips the auth check on an `engine_rev` bump and fails late in
    `checkout.sh`).
  - Fix disk accounting (`preflight.sh:36-47`): do not zero out `work_gb`
    merely because `$work/out/CarlaUE4-Linux-Shipping` exists when
    `compile_carla` is set (for example `--force-carla` or a workspace where
    `$work/engine`/`$work/carla` were pruned), and account for `builder` /
    `rust` base images and the ~10 GB output runtime image in `images_gb` when
    missing.
- **Interrupted in-place move & scripted-file integrity (`checkout.sh`, `sources.sh`)**:
  - In `checkout.sh:19-22`, require **both** `HEAD == $rev` and
    `refs/moq-build/commit == $rev` before taking the early-exit fast path, so
    an interrupted `git checkout -q --detach FETCH_HEAD` (after `HEAD` moved
    but before files finished writing and `$built` updated) is detected instead
    of leaving a half-checked-out tree that `sources.sh` refuses as hand edits.
  - In `sources.sh:104`, record and check the content hash of `--scripted`
    files (`Setup.sh`, `CarlaUE4.uproject`, `CarlaTools.uplugin`) after
    `compile.sh` rewrites them (or refuse unrecorded diffs on scripted files) so
    a developer's hand edit to a scripted file is refused rather than silently
    overwritten.
  - In `sources.sh:107, 124`, stop swallowing `git diff` / `git ls-files` errors
    inside `< <(...)` process substitutions; fail loudly if `git` itself errors.
- **Validate `limits.sh` overrides (`limits.sh:20-45`)**:
  - Reject `BUILD_MEMORY` values below a safe floor (such as `< 1 GiB`, notably
    `BUILD_MEMORY=0`, which currently passes `numfmt` and tells Podman
    `--memory=0` = unlimited memory on a shared host!).
  - Validate `NINJA_JOBS` and `UE_JOBS` overrides as positive integers before
    emitting them.
- **Offline tests (`preflight.test.sh`, `sources.test.sh`)**:
  - Extend `preflight.test.sh` to cover bridge-only mode without `gh`/`git-lfs`,
    `engine_rev` bump auth checking, `--force-carla` disk checking with an
    existing `out/CarlaUE4-Linux-Shipping`, and `BUILD_MEMORY=0` / `NINJA_JOBS=0`
    refusals.
  - Extend `sources.test.sh` to cover interrupted in-place checkout recovery
    (`HEAD == $rev` with stale `refs/moq-build/commit`), hand-edited scripted
    files, and `git` failure propagation.

Public API: none. C ABI / wire: unchanged.

## Related

- [Pin builder apt snapshot, fix compile.sh stage rebuild/invalidation bugs, and test build/compile offline](/quest/m0/build-stage-reproducibility-and-tests.md) - covers the rest of `build.sh` and `compile.sh`
