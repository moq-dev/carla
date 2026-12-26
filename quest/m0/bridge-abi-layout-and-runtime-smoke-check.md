# [S] Lock down C ABI layout assertions and post-build runtime image smoke check

## Goal

C11/C++17 offline checks verify `CarlaBridgeAcquired`'s exact size, alignment,
field offsets, and enum constants, and `build.sh` verifies inside the freshly
built Ubuntu 20.04 runtime image (without a GPU) that `libcarla_bridge.so`
loads cleanly with `RTLD_NOW`, exports every `carla_bridge.h` symbol, and
reports the header's `CARLA_BRIDGE_ABI_VERSION` before printing the image tag.

## Plan

- **Compile-time ABI layout & constant assertions (`tests/plugin/bridge.c`, `tests/plugin/plugin.test.cpp`)**:
  - Add C11 `_Static_assert` checks in `tests/plugin/bridge.c` and C++14/17
    `static_assert` checks in `tests/plugin/plugin.test.cpp` verifying:
    - `sizeof(CarlaBridgeAcquired) == 24` and `_Alignof(CarlaBridgeAcquired) == 8`
      (`alignof` in C++),
    - `offsetof(CarlaBridgeAcquired, slot) == 0`,
      `offsetof(CarlaBridgeAcquired, previous) == 4`,
      `offsetof(CarlaBridgeAcquired, wait) == 8`,
      `offsetof(CarlaBridgeAcquired, ready) == 16`,
    - exact numeric values of `CARLA_BRIDGE_ABI_VERSION`, `CARLA_BRIDGE_RGBA`,
      `CARLA_BRIDGE_BGRA`, and `CARLA_BRIDGE_SLOT_{FRESH,ENCODED,SKIPPED}`.
  - Keep `include/carla_bridge.h` itself byte-identical to `moq-dev/moq`'s copy
    (the assertions live in tests, not the header).
- **Post-build runtime container ABI & dynamic-linker smoke check (`build.sh`, new helper & offline test)**:
  - Currently `build.sh` only checks `cmp -s` on the two `carla_bridge.h`
    copies (`build.sh:43-47`). If a future Rust image bump introduces a
    `GLIBC_2.32+` symbol, drops a shared library absent from Ubuntu 20.04, or
    `ffi.rs`'s `ABI_VERSION` drifts from the header, `build.sh` still prints a
    seemingly valid tag that crashes only when a GPU host spawns the first
    camera.
  - Add a tiny self-contained C ABI checker program compiled against
    `include/carla_bridge.h` inside the existing Debian bullseye bridge build
    container (`$rust`, which already has `gcc` and matches Ubuntu 20.04's
    glibc 2.31 — requiring no `python3` or extra packages inside
    `docker.io/carlasim/carla`), and bind-mount it read-only into a fast
    CPU-only `podman run --rm` against `"$tag"` right after `podman build -t "$tag"`
    (`build.sh:137-140`) to verify:
    1. `dlopen("/workspace/CarlaUE4/Binaries/Linux/libcarla_bridge.so", RTLD_NOW | RTLD_LOCAL)`
       succeeds inside the Ubuntu 20.04 runtime image, resolving every ELF/glibc
       dependency eagerly,
    2. `carla_bridge_abi_version()` resolves and returns `CARLA_BRIDGE_ABI_VERSION`,
    3. every function symbol declared in `include/carla_bridge.h` resolves via
       `dlsym`, and
    4. `ldd` reports no `not found` non-GPU system libraries for
       `libcarla_bridge.so` (and `CarlaUE4-Linux-Shipping`).
  - Add an offline test wired into `just ci` and `.github/workflows/check.yml`
    that compiles the checker on the host and tests it against small
    self-contained stub `.so` fixtures (valid library, wrong ABI version,
    missing symbol, and unresolved undefined symbol) — rather than
    `tests/plugin/bridge.c`'s libraries, whose `model_*` symbols intentionally
    remain undefined for `-rdynamic`.

Public API: none. C ABI / wire: unchanged.

## Related

- [moq-dev/moq#14349](https://github.com/moq-dev/moq/issues/14349) - tracks matching Rust-side `size_of`/`offset_of!` and constant assertions in `demo/carla/bridge/src/ffi/test.rs`
- [Pin builder apt snapshot, fix compile.sh stage rebuild/invalidation bugs, and test build/compile offline](/quest/m0/build-stage-reproducibility-and-tests.md) - adds offline `build.sh`/`compile.sh` test coverage
