# [S] Add runtime ABI version check to carla_bridge.h and MoqBridge

## Goal

Loading an incompatible `libcarla_bridge.so` (especially via
`-moq-bridge-library=`) fails loudly with a clear version mismatch error instead
of resolving unchanged symbol names and corrupting the stack.

## Plan

Settled in the 2026-12-25 audit (maintainer authorized decisions):

- Add `#define CARLA_BRIDGE_ABI_VERSION 1u` and
  `uint32_t carla_bridge_abi_version(void);` to `include/carla_bridge.h` in
  lockstep with `moq-dev/moq`'s `demo/carla/bridge/include/carla_bridge.h`.
- Resolve `carla_bridge_abi_version` in `LoadApi()`
  (`plugin/MoqBridge/Private/MoqBridgeCamera.cpp`), verify the returned version
  matches `CARLA_BRIDGE_ABI_VERSION`, and call `dlclose(Library)` on symbol or
  version mismatch before returning an error.
- Cover the version mismatch and `dlclose` error paths in the offline mock-RHI
  plugin test harness once present.

Public API / C ABI: additive symbol (`carla_bridge_abi_version`) coordinated
across `moq-dev/carla` and `moq-dev/moq`. Wire: none.

## Waiting

- moq-dev/moq: add `CARLA_BRIDGE_ABI_VERSION` and `carla_bridge_abi_version()`
  to `demo/carla/bridge/include/carla_bridge.h` and `src/ffi.rs` in
  [moq-dev/moq#14100](https://github.com/moq-dev/moq/issues/14100) so both
  header copies stay byte-identical for `build.sh`.

## Related

- [Harden MoqBridge Vulkan RHI sync, bounds, and teardown](/quest/m0/plugin-vulkan-safety.md)
- [Add offline C/C++ ABI checks and mock-RHI plugin tests to CI](/quest/m0/offline-plugin-tests.md)
