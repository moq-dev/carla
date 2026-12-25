# [M] Content-hash build stages, preserve UBT mtimes, and add bridge-only fast path

## Goal

Bridge-only Rust changes rebuild the runtime image in ~15–30 s without
re-running the CARLA container, incremental plugin C++ edits skip unchanged
CARLA build stages and preserve UBT's makefile cache, updating an existing
patch re-applies cleanly onto a cached checkout, and container builds are
pinned and layer-cached.

## Plan

Settled in the 2026-12-25 audit (maintainer authorized decisions):

- **Bridge-only fast path (`build.sh`):** Hash CARLA build inputs (`carla_rev`,
  `engine_rev`, `patches/`, `plugin/MoqBridge/`, `include/carla_bridge.h`,
  `compile.sh`, `builder.Containerfile`) into `$work/stamps/carla-shipping.sha256`
  and skip the `moq-carla-build` container when the hash and `$work/out/`
  artifacts match (with `--force-carla` / `--bridge-only` flags for manual
  control).
- **Content-hashed CARLA stages (`compile.sh`):**
  - Key `$stamps/engine-deps` and `$stamps/engine-setup` on `engine_rev`
    instead of empty marker files.
  - Add input-hashed stamps for `Setup.sh` (`carla_rev` + `Setup.sh`),
    `BuildLibCarla.sh --server` + `--client` + RPC gtest (`carla_rev` +
    `patches/rpc-idle-wait.patch`), and `BuildOSM2ODR.sh` + `BuildUE4Plugins.sh`
    (`carla_rev`).
  - Clean up the temporary `$module` directory in `compile.sh` with a `trap`.
- **Preserve UBT makefile mtimes (`sources.sh`, `compile.sh`):** Generate
  scripted edits (`Setup.sh`, `OptionalModules.ini`, `CarlaUE4.uproject`,
  `CarlaTools.uplugin`) into temp files and overwrite only on `cmp -s`
  mismatch (matching `--overlay`), so unchanged files keep their timestamps and
  do not invalidate UnrealBuildTool's makefile cache.
- **Updateable patches on cached checkouts (`sources.sh`, `sources.test.sh`,
  `checkout.sh`):**
  - Record the last-applied patch hashes in a stamp so updating an existing
    patch cleanly resets the previously-patched files and applies the new patch
    while still refusing unrecorded hand-edits; cover this path in
    `sources.test.sh`.
  - Allow `checkout.sh` (or a pre-checkout reset helper sharing `sources.sh`'s
    recorded patch-hash stamp) to update a cached checkout to a new `$rev`
    in-place via shallow fetch whenever the checkout holds only the build's
    recorded patches, scripted edits, and overlay (resetting those build-owned
    changes before fetching and re-applying via `sources.sh`), while still
    refusing any checkout carrying unrecorded edits. Cover this rev-bump flow
    in `sources.test.sh`.
- **Container hygiene & closing `#6` (`builder.Containerfile`,
  `runtime.Containerfile`, `build.sh`, `.containerignore`):**
  - Split `libcarla_bridge.so` into its own final `COPY` layer in
    `runtime.Containerfile` so Podman reuses the `CarlaUE4-Linux-Shipping` +
    `.sym` layer on bridge-only rebuilds.
  - Pin `builder.Containerfile`'s `ubuntu:22.04` base image by digest and add
    `.containerignore` excluding `.git/`, `quest/`, and tests.
  - Add `--replace` to both `podman run` calls in `build.sh` (preventing
    container-name collisions after an interrupted run) and add `ionice -c3` to
    the bridge build container.
  - Resolve [#6](https://github.com/moq-dev/carla/issues/6): `bridge/Cargo.lock`
    no longer contains `openh264` (its only `cc` dep is Haiku-only
    `iana-time-zone-haiku`), so test whether `rust:1.98.0-slim-bullseye` links
    the `cdylib` (or needs `gcc`/`libc6-dev` or `rust-lld`) and either switch
    images or replace the stale `openh264` comment with the real reason.

Public API: none. Wire: none.

## Closes

- [#6](https://github.com/moq-dev/carla/issues/6)
