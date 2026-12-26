# [M] Consolidate build pins, overlay manifest, host scripts, and check runners

## Goal

All build pins and image references live in one declarative `build.env`, the
CARLA runtime overlay flows from a single staged directory tree into a
two-layer `runtime.Containerfile` without triplicated file lists, the redundant
single-caller host wrapper scripts (`limits.sh`, `preflight.sh`, `checkout.sh`)
collapse into a sourced host library with shared container/git helpers, and
`justfile` and `.github/workflows/check.yml` share one canonical offline check
runner while preserving `./build.sh`'s exact external CLI and stdout contract.

## Plan

- **Single declarative build manifest (`build.env`)**:
  - Centralize the pins currently scattered across `build.sh` and
    `runtime.Containerfile` into a root `build.env` sourced by `build.sh`,
    `compile.sh`, and host tests:
    - `CARLA_RELEASE`, `CARLA_URL`, `CARLA_REV`,
    - `ENGINE_URL`, `ENGINE_REV`,
    - `RUST_TOOLCHAIN` and `RUST_IMAGE="docker.io/library/rust:${RUST_TOOLCHAIN}-slim-bullseye@sha256:..."`
      (eliminating the duplicated `1.98.0` version string between `rust=` and
      `RUSTUP_TOOLCHAIN=`),
    - `BUILDER_IMAGE`, and `RUNTIME_BASE_IMAGE` (eliminating `preflight.sh`'s
      `sed -n 's/^FROM //p'` scraping of `runtime.Containerfile`).
  - Keep incremental `$CARLA_BUILD` bind-mount builds rather than folding the
    40 GB UE4 compilation into a stateless multi-stage `Containerfile`, so
    incremental rebuild caching stays intact.
- **Partition internal scripts by cache-invalidation scope**:
  - Consolidate the three single-caller host scripts (`limits.sh`,
    `preflight.sh`, `checkout.sh`) into a sourced library `scripts/host-lib.sh`
    exposing `compute_limits`, `run_preflight`, `checkout_repo` (accepting an
    optional branch name such as `ue4/$CARLA_RELEASE` instead of running a
    separate `git checkout -B` in `build.sh`), `epic_git` (deduplicating the
    `-c credential.helper= -c 'credential.helper=!gh auth git-credential'`
    flags across preflight and engine checkout), and `run_container`
    (deduplicating `--rm --replace --userns=keep-id --security-opt label=disable`,
    `--memory`, `nice -n 19 ionice -c3`, and `9>&-` across bridge and CARLA
    container runs). Delete the standalone root `limits.sh`, `preflight.sh`,
    and `checkout.sh` wrappers.
  - Because sourced functions run inside the caller's shell (losing subprocess
    `exit` isolation and Bash's `set -e` inside `if`/`!`/`||` contexts), every
    function in `scripts/host-lib.sh` must use `return` rather than `exit`
    (notably replacing `checkout.sh`'s `exit 0` early-success paths so cached
    checkouts do not terminate `build.sh` early) and propagate every fallible
    command explicitly with `|| return` so failure tests invoking
    `if checkout_repo ...` cannot continue past a failed fetch.
  - Place container-side CARLA build scripts under `scripts/carla/`
    (`compile.sh`, `sources.sh`, and any stage helper extracted by
    `/quest/m0/build-stage-reproducibility-and-tests.md`).
  - Keep `./build.sh` at the repository root with its unchanged CLI
    (`build.sh [--force-carla | --bridge-only] <moq checkout>`) and stdout
    image-tag contract (referenced by `moq-dev/moq`'s `demo/carla/README.md`).
  - Hash only CARLA-affecting inputs in `build.sh`'s `carla_inputs`:
    `CARLA_REV`, `CARLA_RELEASE`, `ENGINE_REV` (explicitly excluding
    `RUST_TOOLCHAIN`, `RUST_IMAGE`, and `RUNTIME_BASE_IMAGE`), plus whole
    directories/manifests `builder.Containerfile`, `scripts/carla`, `config`
    (when present), `include/carla_bridge.h`, `patches`, and `plugin/MoqBridge`.
    Host-only changes (`build.sh`, `scripts/host-lib.sh`, `scripts/check.sh`,
    `runtime.Containerfile`, `justfile`) and bridge-image bumps must never
    invalidate `carla_stamp`.
- **Single-source runtime overlay directory (`compile.sh`, `build.sh`, `runtime.Containerfile`)**:
  - Replace the triplicated 6-file list across `compile.sh`, `build.sh`'s
    `carla_state()`, and `runtime.Containerfile` with a staged directory tree
    under `/work/out/carla/` mirroring `/workspace/CarlaUE4/`
    (`Binaries/Linux/CarlaUE4-Linux-Shipping{,.sym}`,
    `Config/OptionalModules.ini`, `CarlaUE4.uproject`,
    `Plugins/CarlaTools/CarlaTools.uplugin`, `Plugins/Carla/Carla.uplugin`).
  - Have `compile.sh` populate `/work/out/carla.staging` and atomically swap it
    into `/work/out/carla`, and remove only the six named legacy flat CARLA
    files (`CarlaUE4-Linux-Shipping`, `CarlaUE4-Linux-Shipping.sym`,
    `OptionalModules.ini`, `CarlaUE4.uproject`, `CarlaTools.uplugin`,
    `Carla.uplugin`) from `/work/out/` — leaving `/work/out/libcarla_bridge.so`
    (which `build.sh` places there before running `compile.sh`) untouched.
  - Have `build.sh`'s `carla_state()` hash every file under `$work/out/carla`
    dynamically via sorted `find`, hash `$work/out/carla/Binaries/Linux/CarlaUE4-Linux-Shipping`
    for the image tag/label, update `run_preflight` and `preflight.test.sh`'s
    finished-build fixture to `$work/out/carla/Binaries/Linux/CarlaUE4-Linux-Shipping`
    (unless `/quest/m1/preflight-checkout-and-limits-hardening.md` has already
    replaced that check), and pass `--build-arg BASE_IMAGE="$RUNTIME_BASE_IMAGE"`
    when building `runtime.Containerfile`.
  - Simplify `runtime.Containerfile` to `ARG BASE_IMAGE` / `FROM ${BASE_IMAGE}`
    and two declarative layers:
    1. `COPY --chown=carla:carla carla/ /workspace/CarlaUE4/`
    2. `COPY --chown=carla:carla libcarla_bridge.so /workspace/CarlaUE4/Binaries/Linux/`
       (last on its own so bridge-only rebuilds reuse the CARLA layer).
- **Unify offline checks (`scripts/check.sh`, `justfile`, `.github/workflows/check.yml`)**:
  - Add `scripts/check.sh` as the single check entrypoint invoked by both
    `just ci` (keeping `justfile`'s Nix fallback when `shellcheck` or `cc`/`c++`
    is absent from `PATH`) and `.github/workflows/check.yml`, linting every
    tracked shell script (`git ls-files -z '*.sh' | xargs -0 shellcheck`) so
    scripts under `scripts/` are never missed, and running every offline
    `*.test.sh` suite from one authoritative list. Keep `./build.sh` as the
    single build entrypoint rather than adding duplicate `just` build wrappers.
- **Update offline tests and docs (`preflight.test.sh`, `sources.test.sh`, `build.test.sh`, `README.md`)**:
  - Update `preflight.test.sh` and `sources.test.sh` to source
    `scripts/host-lib.sh` and exercise `scripts/carla/sources.sh`.
  - Add an offline regression test confirming that modifying `RUST_IMAGE`,
    `RUNTIME_BASE_IMAGE`, `scripts/host-lib.sh`, or `scripts/check.sh` does not
    change `carla_inputs`, while adding or editing a file under `scripts/carla/`
    does.
  - Update `README.md`'s layout tree and script references.

Public API: `./build.sh` CLI/stdout and `just ci` unchanged. C ABI / wire:
unchanged.

## Related

- [Pin builder apt snapshot, fix compile.sh stage rebuild/invalidation bugs, and test build/compile offline](/quest/m0/build-stage-reproducibility-and-tests.md) - extracts `stage()` helper and adds `compile.test.sh` / `build.test.sh`
- [Lock down C ABI layout assertions and post-build runtime image smoke check](/quest/m0/bridge-abi-layout-and-runtime-smoke-check.md) - adds the post-build runtime image check inside `build.sh`
- [Fix preflight disk/bridge-only/engine-rev checks, checkout recovery, and limits bounds](/quest/m1/preflight-checkout-and-limits-hardening.md) - fixes host preflight, checkout, sources, and limits edge cases consolidated here
- [Replace scripted CARLA mutations with a declarative build-config patch](/quest/m2/declarative-carla-build-patch.md) - adds `config/OptionalModules.ini` and removes `--scripted` from `sources.sh`
