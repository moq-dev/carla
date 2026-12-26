# [S] Fix preflight bridge-only/engine-rev checks and limits override bounds

## Goal

`preflight.sh` does not fail bridge-only rebuilds for missing CARLA tools or
Epic access, catches missing Epic access on `engine_rev` bumps and low disk on
pruned-checkout rebuilds, and `limits.sh` rejects zero or invalid
`BUILD_MEMORY` / job overrides.

## Plan

- **Mode- and rev-aware `preflight.sh` (`preflight.sh`, `build.sh:97`)**:
  - Change `preflight.sh`'s interface to
    `preflight.sh <workspace> [<engine url> <engine rev>]`: `build.sh:97` passes
    `"$engine_url" "$engine_rev"` only when `compile_carla` is non-empty, and
    omits them when CARLA is cached or `--bridge-only` is active.
  - When CARLA is skipped (1 argument), require only `podman` (skipping `git`,
    `git-lfs`, `gh`, and the Epic `ls-remote` probe) and set `work_gb=0` so only
    missing runtime base image space is checked.
  - When CARLA will compile (3 arguments), require `git`, `git-lfs`, `gh`, and
    `podman`; run the Epic `ls-remote` check whenever
    `$(git -C "$work/engine" rev-parse HEAD 2>/dev/null)` differs from
    `<engine rev>` (fixing `preflight.sh:21`'s `[[ ! -e "$work/engine" ]]`,
    which skips auth verification on an `engine_rev` bump); and set `work_gb=0`
    only when `$work/out/CarlaUE4-Linux-Shipping`, `$work/engine`, and
    `$work/carla` all exist (keeping incremental edits on a finished workspace
    unblocked while still checking `40 - du` when `$work/engine` or
    `$work/carla` was pruned). Keep `images_gb` simple
    (`runtime.Containerfile`'s 20 GB base image via `podman image exists`).
- **Validate `limits.sh` overrides (`limits.sh:20-45`)**:
  - Require `BUILD_MEMORY` to be at least `1 GiB` (`mib >= 1024`), rejecting
    `BUILD_MEMORY=0` (which currently passes `numfmt` and tells Podman
    `--memory=0` = unlimited memory on a shared host).
  - Validate `NINJA_JOBS` and `UE_JOBS` overrides match `^[1-9][0-9]*$` before
    emitting them (rejecting `0`, which tells `ninja -j 0` to run unbounded
    jobs).
- **Scope boundary (intentional non-goals)**:
  - Do not add a `refs/moq-build/pending` SIGKILL recovery state machine or
    stale `index.lock` cleanup to `checkout.sh` (CARLA 0.9.16 rev bumps are
    rare, and `checkout.sh` already fails loudly telling the user to move the
    cache aside).
  - Do not add hashed `--scripted` tracking, legacy migration, or
    process-substitution rewrites to `sources.sh` (`compile.sh` unconditionally
    rewrites `--scripted` files from `HEAD`, so cache edits to them can never
    ship).
  - Do not micro-account `builder.Containerfile` / `$rust` image sizes or
    overlay headroom in `preflight.sh` (`runtime.Containerfile`'s 20 GB base
    image dominates).
- **Offline tests (`preflight.test.sh`)**:
  - Update `preflight.test.sh` to the 1-or-3 argument interface and cover
    bridge-only mode without `git`/`git-lfs`/`gh`, `engine_rev` mismatch Epic
    auth checking, finished-workspace incremental builds (`out/` + `engine/` +
    `carla/` present) vs pruned-checkout disk checking (`out/` present without
    `engine/` or `carla/`), and `BUILD_MEMORY=0` / `BUILD_MEMORY=512m` /
    `NINJA_JOBS=0` / `UE_JOBS=abc` refusals.

Public API: none. C ABI / wire: unchanged.

## Related

- [Fix compile.sh stage wipe-loop, invalidation, and build logging](/quest/m0/build-stage-reproducibility-and-tests.md) - fixes `compile.sh` stage resume/invalidation and `build.sh` logging
