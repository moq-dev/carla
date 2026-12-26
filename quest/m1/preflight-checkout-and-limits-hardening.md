# [S] Fix preflight disk/bridge-only/engine-rev checks, checkout recovery, and limits bounds

## Goal

`preflight.sh`, `checkout.sh`, `sources.sh`, and `limits.sh` avoid false
failures on bridge-only rebuilds, avoid false passes on `engine_rev` bumps or
low-disk `--force-carla` runs, recover cleanly from an interrupted in-place
checkout move, refuse hand-edits to scripted files, and reject zero/nonsense
`BUILD_MEMORY` or job overrides.

## Plan

- **Mode- and rev-aware `preflight.sh` (`preflight.sh`, `build.sh:97`)**:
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
  - Fix disk accounting (`preflight.sh:36-48`): do not zero out `work_gb`
    merely because `$work/out/CarlaUE4-Linux-Shipping` exists when
    `compile_carla` is set (for example `--force-carla` or a workspace where
    `$work/engine`/`$work/carla` were pruned). For Podman storage
    (`images_gb`), count only missing base images (`runtime.Containerfile`'s
    `FROM` ~20 GB, `builder.Containerfile`'s base/packages, and `build.sh`'s
    `$rust` image when absent via `podman image exists`) plus the small size of
    the overlaid files (~1 GB headroom, not the base image's size, since Podman
    overlay storage shares base layers).
- **Interrupted in-place move & scripted-file integrity (`checkout.sh`, `sources.sh`)**:
  - Keep `checkout.sh:19-22`'s `HEAD == $rev` fast path intact (since
    `git checkout --detach` writes the tree/index first and moves `HEAD` last,
    so a kill between `checkout.sh:38` and `:39` leaves a complete tree that
    the fast path repairs cleanly).
  - Instead, recover the real interrupted-move state (kill during
    `checkout.sh:38`'s file writes, leaving `HEAD` at the old commit with partly
    new files and possibly a leftover `.git/index.lock`): after
    `sources.sh --reset` succeeds (`checkout.sh:33`), record a pending target
    ref (such as `refs/moq-build/pending`) *before* running
    `git checkout -q --detach FETCH_HEAD`, and delete it right after
    `git update-ref "$built" "$rev"`. On retry, when `refs/moq-build/pending`
    is present and `HEAD == $built` (and `build.sh`'s workspace lock guarantees
    no live build owns the checkout), clean any stale `.git/index.lock` and
    finish the move with `git checkout -q --force --detach FETCH_HEAD` instead
    of letting `sources.sh --reset` refuse the half-moved tree as hand edits.
  - In `sources.sh:95, 107-110, 136`, record the expected content hash of each
    `--scripted` file (`scripted <sha256> <file>`) **before** `compile.sh`
    rewrites it (matching how `sources.sh` builds expected patched files and
    appends `$wanted` to `$record` before touching `$checkout`), and accept
    legacy hashless `scripted <file>` lines from existing workspaces once so
    upgrading workspaces are not falsely refused while future hand edits to
    scripted files are refused rather than silently overwritten.
  - In `sources.sh:114, 127`, stop swallowing `git diff` / `git ls-files` errors
    inside `< <(...)` process substitutions; fail loudly if `git` itself errors.
- **Validate `limits.sh` overrides (`limits.sh:20-45`)**:
  - Reject `BUILD_MEMORY` values below a safe floor (such as `< 1 GiB`, notably
    `BUILD_MEMORY=0`, which currently passes `numfmt` and tells Podman
    `--memory=0` = unlimited memory on a shared host).
  - Validate `NINJA_JOBS` and `UE_JOBS` overrides as positive integers before
    emitting them.
- **Offline tests (`preflight.test.sh`, `sources.test.sh`)**:
  - Extend `preflight.test.sh` to cover bridge-only mode without `gh`/`git-lfs`,
    `engine_rev` bump auth checking, `--force-carla` disk checking with an
    existing `out/CarlaUE4-Linux-Shipping`, realistic missing-base-image plus
    overlay headroom accounting (preserving the 8 GB cached-base rebuild case),
    and `BUILD_MEMORY=0` / `NINJA_JOBS=0` refusals.
  - Extend `sources.test.sh` to cover interrupted in-place checkout recovery
    (pending marker + old `HEAD` + partly overwritten files / stale `index.lock`
    and `HEAD == $rev` ref repair), hashed scripted files + legacy hashless
    migration + hand-edited scripted refusal, and `git` failure propagation.

Public API: none. C ABI / wire: unchanged.

## Related

- [Pin builder apt snapshot, fix compile.sh stage rebuild/invalidation bugs, and test build/compile offline](/quest/m0/build-stage-reproducibility-and-tests.md) - covers the rest of `build.sh` and `compile.sh`
