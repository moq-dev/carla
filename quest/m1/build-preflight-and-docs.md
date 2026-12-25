# [S] Add build preflight checks, auto-sized concurrency, and accurate GPU setup docs

## Goal

Fresh Linux NVIDIA GPU boxes can run `./build.sh` and launch the CARLA demo
cleanly without hitting silent OOM kills, opaque Epic auth failures, disk
exhaustion, or contradictory `CARLA_IMAGE` instructions.

## Plan

Settled in the 2026-12-25 audit (maintainer authorized decisions):

- **Preflight checks (`build.sh`):** Before starting containers or clones,
  check that `podman`, `git-lfs`, and `gh` are installed, verify Epic
  `CarlaUnreal/UnrealEngine` access (when `$work/engine` is not yet cached),
  and warn/fail clearly if free disk space is below the real ~60 GB combined
  requirement (`$CARLA_BUILD` + Podman storage).
- **Host-aware concurrency & memory defaults (`build.sh`):** Derive default
  `NINJA_JOBS`, `UE_JOBS`, and `BUILD_MEMORY` from `nproc` and `/proc/meminfo`
  (capped safely below host RAM so 16–32 GB workstations do not OOM-kill
  clang/ld) while preserving explicit env-var overrides.
- **Accurate setup docs (`README.md`):**
  - Explicitly state the NVIDIA GPU requirement, minimum driver/VRAM/NVENC
    session constraints, RAM requirements, ~55–60 GB total disk footprint, and
    Epic-GitHub account linking steps.
  - Fix the contradictory `CARLA_IMAGE` instruction (`README.md:33`): `just
    carla server` (`moq/demo/carla/sim/server.sh`) currently requires
    `CARLA_IMAGE=<tag>` in the environment while `carla.env` is read by
    systemd (coordinated with
    [moq-dev/moq#14101](https://github.com/moq-dev/moq/issues/14101)).

Public API: none. Wire: none.
