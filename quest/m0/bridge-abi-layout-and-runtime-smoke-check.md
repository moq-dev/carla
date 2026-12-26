# [S] Lock down C ABI layout assertions and post-build runtime image smoke check

## Goal

C11/C++17 offline checks verify `CarlaBridgeAcquired`'s exact size, alignment,
field offsets, and enum constants, and `build.sh` verifies inside the freshly
built Ubuntu 20.04 runtime image (without a GPU) that `libcarla_bridge.so`
loads cleanly with `RTLD_NOW`, exports every `carla_bridge.h` symbol, and
reports the header's `CARLA_BRIDGE_ABI_VERSION` before printing the image tag.

## Plan

- **Compile-time ABI layout & constant assertions (`tests/plugin/bridge.c`, `plugin.test.sh`)**:
  - Add C11 `_Static_assert` checks (and C++14/17 `static_assert` checks in
    `tests/plugin/plugin.test.cpp`) verifying:
    - `sizeof(CarlaBridgeAcquired) == 24` and `_Alignof(CarlaBridgeAcquired) == 8`,
    - `offsetof(CarlaBridgeAcquired, slot) == 0`,
      `offsetof(CarlaBridgeAcquired, previous) == 4`,
      `offsetof(CarlaBridgeAcquired, wait) == 8`,
      `offsetof(CarlaBridgeAcquired, ready) == 16`,
    - exact numeric values of `CARLA_BRIDGE_ABI_VERSION`, `CARLA_BRIDGE_RGBA`,
      `CARLA_BRIDGE_BGRA`, and `CARLA_BRIDGE_SLOT_{FRESH,ENCODED,SKIPPED}`.
  - Keep `include/carla_bridge.h` itself byte-identical to `moq-dev/moq`'s copy
    (the assertions live in tests, not the header).
- **Post-build runtime container ABI & dynamic-linker smoke check (`build.sh`, new offline test)**:
  - Currently `build.sh` only checks `cmp -s` on the two `carla_bridge.h`
    copies (`build.sh:42-46`). If a future Rust image bump introduces a
    `GLIBC_2.32+` symbol, drops a shared library absent from Ubuntu 20.04, or
    `ffi.rs`'s `ABI_VERSION` drifts from the header, `build.sh` still prints a
    seemingly valid tag that crashes only when a GPU host spawns the first
    camera.
  - Right after `podman build -t "$tag" ... -f "$here/runtime.Containerfile"`
    (`build.sh:136-138`), run a fast CPU-only container check against `"$tag"`
    (no `--device` needed) that:
    1. checks `ldd` on `/workspace/CarlaUE4/Binaries/Linux/libcarla_bridge.so`
       (and `CarlaUE4-Linux-Shipping` for non-GPU system libs) has no `not found`
       entries,
    2. loads `/workspace/CarlaUE4/Binaries/Linux/libcarla_bridge.so` via
       `RTLD_NOW` (e.g. Python `ctypes.CDLL(..., mode=os.RTLD_NOW)` inside the
       image) so every glibc/ELF symbol resolves eagerly against the container's
       Ubuntu 20.04 libraries,
    3. calls `carla_bridge_abi_version()` and checks it equals the
       `CARLA_BRIDGE_ABI_VERSION` parsed from `include/carla_bridge.h`, and
    4. verifies every function symbol declared in `include/carla_bridge.h`
       resolves on the loaded library.
  - Extract the check script/helper so it can be unit-tested offline in `just ci`
    and `.github/workflows/check.yml` against the mock `.so` libraries built by
    `plugin.test.sh` (missing symbol, wrong ABI version, valid library).

Public API: none. C ABI / wire: unchanged.

## Related

- [moq-dev/moq#14349](https://github.com/moq-dev/moq/issues/14349) - tracks matching Rust-side `size_of`/`offset_of!` and constant assertions in `demo/carla/bridge/src/ffi/test.rs`
- [Pin builder apt snapshot, fix compile.sh stage rebuild/invalidation bugs, and test build/compile offline](/quest/m0/build-stage-reproducibility-and-tests.md) - adds offline `build.sh`/`compile.sh` test coverage
