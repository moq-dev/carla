# [S] Replace scripted CARLA mutations with a declarative build-config patch

## Goal

Every modification to tracked CARLA files applies through `sources.sh`'s
content-hashed patch path (`patches/`), `compile.sh` drops its imperative
`sed`/`python3` mutation wrappers (`scripted()`, `edit_setup()`,
`edit_project()`, `edit_plugin()`), and `sources.sh` deletes the `--scripted`
mechanism altogether so hand edits to CARLA build files cannot bypass source
integrity checks.

## Plan

- **Replace the three `--scripted` edits with `patches/carla-build-config.patch`**:
  - Today `compile.sh` runs a separate imperative mutation pipeline
    (`scripted()`, `edit_setup()`, `edit_project()`, `edit_plugin()`) for three
    static edits on the pinned CARLA commit
    `294096eb1c38eabf246e4f3a9cdab704e33a7f4c`:
    1. `Util/BuildTools/Setup.sh` (`LIBPNG_REPO` pointing at SourceForge's
       `older-releases/${LIBPNG_VERSION}/` path, plus any upstream download
       hardening added to `edit_setup()` by
       `/quest/m0/build-stage-reproducibility-and-tests.md` if that quest lands
       first — fold every `Setup.sh` edit `edit_setup()` performs at the time
       this lands into the patch before deleting `edit_setup()`),
    2. `Unreal/CarlaUE4/CarlaUE4.uproject` (disabling `MDL` and `SimReady` via
       `enable_simready_to_uproject.py`; `enable_carsim_to_uproject.py` is
       already a no-op because `CarSim` is `"Enabled": false` at this commit),
    3. `Unreal/CarlaUE4/Plugins/CarlaTools/CarlaTools.uplugin` (setting
       `SimReady` from `"Enabled": true` to `"Enabled": false`).
  - Express all three static edits as a single unified diff in
    `patches/carla-build-config.patch` (automatically syntax-checked by
    `patches.test.sh` and content-hashed by `sources.sh` and `build.sh`).
  - Pass `patches/carla-build-config.patch` to `sources.sh` in `compile.sh`
    alongside `patches/rpc-idle-wait.patch` and `patches/bridge-camera.patch`,
    and delete `scripted()`, `edit_setup()`, `edit_project()`, and
    `edit_plugin()` from `compile.sh`. Keep `OptionalModules.ini` (untracked in
    CARLA) written inline via `put()` in `compile.sh` so `build.sh`'s
    `carla_inputs` needs no extra file or directory.
- **Delete `--scripted` from `sources.sh` with clean cached-workspace upgrade**:
  - Remove `--scripted` flag parsing, the `scripted` array, and `scripted`
    record emission from `sources.sh`.
  - Keep one-time read tolerance for legacy `scripted <file>` (or
    `scripted <sha256> <file>`, if
    `/quest/m1/preflight-checkout-and-limits-hardening.md` landed first)
    entries already recorded in an existing workspace's `.git/moq-build/sources`:
    treat a matching legacy record as `stale` so an upgrading workspace resets
    those tracked files to `HEAD`, applies `patches/carla-build-config.patch`,
    and rewrites the record with only `patched` and `overlay` entries.
  - Refuse any unrecorded hand edit to `Setup.sh`, `CarlaUE4.uproject`, or
    `CarlaTools.uplugin` through the exact same `patched <sha256> <file>` check
    used for `rpc-idle-wait.patch` and `bridge-camera.patch`.
- **Update offline tests and docs (`sources.test.sh`, `patches.test.sh`, `README.md`)**:
  - Remove `--scripted` invocations from `sources.test.sh` and add offline
    tests covering one-time migration from both hashless `scripted <file>` and
    hashed `scripted <sha256> <file>` records, refusal of hand-edited
    config/build files, and validation of `patches/carla-build-config.patch`
    under `patches.test.sh`.
  - Update `README.md` (`What the build does`) to include
    `patches/carla-build-config.patch` and remove references to "the build's
    own scripted edits".

Public API: none. C ABI / wire: unchanged.

## Related

- [Fix preflight disk/bridge-only/engine-rev checks, checkout recovery, and limits bounds](/quest/m1/preflight-checkout-and-limits-hardening.md) - deleting `--scripted` supersedes that quest's hashed `--scripted` tracking once this lands
- [Pin builder apt snapshot, fix compile.sh stage rebuild/invalidation bugs, and test build/compile offline](/quest/m0/build-stage-reproducibility-and-tests.md) - touches `compile.sh` (`edit_setup()`) and adds offline `compile.test.sh` / `build.test.sh`
