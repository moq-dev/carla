# [S] Move CARLA to moq-dev/demos and archive this repository

## Goal

Retire `moq-dev/carla` with a clear archival pointer to `moq-dev/demos` once
the CARLA 0.9.16 source build (`build.sh`, `compile.sh`, `patches/`,
`plugin/MoqBridge/`, `include/carla_bridge.h`) and `moq-dev/moq`'s
`demo/carla/` (`bridge/`, `sim/`, `web/`, and hosted deploy) have been
consolidated in `moq-dev/demos` against published `moq` crates and packages and
verified on a real Linux NVIDIA GPU host.

Non-goals: porting files into `moq-dev/demos` from this PR (cross-repository
work lives in `moq-dev/demos` first), upgrading CARLA to 0.10/UE5, or adding
further build-script hardening or synthetic UE4 mocks here before the move.

## Plan

Decided 2026-12-27 (maintainer, `/quest-plan` first-principles audit): move
CARLA into a unified `moq-dev/demos` repository alongside the other MoQ demos
(matching `moq-dev/moq`'s `quest/0.23/remove-demo-carla.md` and
`quest/0.23/remove-demo-boy.md`), collapsing the split-repo `carla_bridge.h`
duplication and separate `moq` checkout argument to `build.sh`, and keep
`moq-dev/carla` in maintenance-only mode until then (rejected: moving
`demo/carla/` into `moq-dev/carla`, or continuing to invest in standalone
build-script hardening here).

Steps (once `moq-dev/demos` owns the consolidated CARLA tree and has passed a
real `./build.sh` + live NVIDIA GPU session):

1. Prepend a `> [!WARNING]` archival notice to `README.md` pointing readers and
   links to `moq-dev/demos` (matching `moq-dev/moq-ingest`), keeping existing
   source and patch files in place for historical reference.
2. Delete the remaining `quest/` files in the same PR so nothing stale remains
   once the repository becomes read-only, leaving only the GitHub archive as a
   maintainer follow-up.

Known script issues dropped from this repository's backlog to handle or accept
during the move: `compile.sh:38-43` (`stage()` re-wipes `$carla/Build` on retry
after an interrupted rebuild) and `limits.sh:20-29` (`BUILD_MEMORY=0` passes
`numfmt` as unlimited memory to Podman).

Public API: none. C ABI / wire: unchanged.

## Waiting

- Maintainer (action): after `/quest/m0/vulkan-device-loss-and-capability-guards.md` lands, create `moq-dev/demos`, move `moq-dev/carla` (build scripts, `patches/`, `plugin/MoqBridge/`, and a single `include/carla_bridge.h`) alongside `moq-dev/moq`'s `demo/carla/` (`bridge/`, `sim/`, `web/`, and hosted demo deploy) against published `moq` crates/PyPI/npm packages, and verify one real `./build.sh` plus a live NVIDIA GPU session; verify by checking `gh repo view moq-dev/demos`, its consolidated CARLA tree on `main`, and recorded evidence of the GPU run (such as a linked PR or comment with the built image tag and live session result)

## Related

- [Fix MoqBridge device-loss teardown and lost-target reporting](/quest/m0/vulkan-device-loss-and-capability-guards.md) - land this last runtime fix before copying `plugin/MoqBridge/` and `patches/bridge-camera.patch` into `moq-dev/demos`
