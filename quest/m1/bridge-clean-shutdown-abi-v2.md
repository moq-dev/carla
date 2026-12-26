# [S] Coordinate clean bridge shutdown on engine exit (ABI v2)

## Goal

`CarlaUE4-Linux-Shipping` tears down `libcarla_bridge.so`'s background threads,
Unix socket, and NVENC/CUDA contexts deterministically before `VulkanRHI` /
`exit()` teardown on `SIGTERM`, avoiding live bridge/CUDA threads running across
process DSO destructors.

## Plan

- **Clean process shutdown (`include/carla_bridge.h`, `plugin/MoqBridge/Private/MoqBridgeModule.cpp`, `plugin/MoqBridge/Private/MoqBridgeCamera.cpp`)**:
  - Currently `FMoqBridgeModule` (`MoqBridgeModule.cpp`) implements only
    `StartupModule()` with no shutdown hook, and `include/carla_bridge.h` has
    no process-level teardown function. When `carla-sim.service` stops on
    `SIGTERM`, `ASceneCaptureCamera::EndPlay()` closes sources while
    `libcarla_bridge.so`'s `static BRIDGE` listener thread, worker read/write
    threads, and per-stream threads holding active NVENC/CUDA sessions stay
    alive across UE4's `VulkanRHI` teardown and `exit()` DSO destructors.
  - If ABI v2 is chosen below:
    - Bump `CARLA_BRIDGE_ABI_VERSION` to `2u` and add
      `void carla_bridge_shutdown(void);` (and optionally a status return on
      `carla_bridge_source_close` so a timed-out GPU wait in `Source::drop`
      signals the plugin to leak slots instead of destroying in-flight Vulkan
      memory) in lockstep with `moq-dev/moq`'s
      `demo/carla/bridge/include/carla_bridge.h`.
    - Resolve `carla_bridge_shutdown` in `LoadApi()`, register an
      `FCoreDelegates::OnPreExit` callback in `FMoqBridgeModule` (running before
      `RHIExit()` and `exit()`), flush rendering commands, call
      `carla_bridge_shutdown()` idempotently, and refuse any subsequent
      `IMoqBridgeCamera::Open()`.
    - Test `OnPreExit` shutdown ordering, idempotency, and missing-symbol
      refusal in `tests/plugin/`.

Public API / C ABI: bumps `CARLA_BRIDGE_ABI_VERSION` to `2u` if
`carla_bridge_shutdown` (and/or `carla_bridge_source_close` status) is added,
coordinated with `moq-dev/moq`. Wire: unchanged.

## Waiting

- Maintainer: How should `MoqBridge` tear down `libcarla_bridge.so` on simulator `SIGTERM`?
  - Bump `CARLA_BRIDGE_ABI_VERSION` to `2u` and add `carla_bridge_shutdown()` hooked via `FCoreDelegates::OnPreExit` (Recommended) - deterministically stops bridge threads, drops NVENC/CUDA contexts before `RHIExit()`/`exit()`, unlinks the socket, and lets ABI v2 also carry a bounded-timeout status on `carla_bridge_source_close`
  - Keep C ABI v1 and handle idle encoder release in `moq-dev/moq` alone - avoids a coordinated ABI bump, but leaves listener/read/write threads alive into libc `exit()` DSO teardown and leaves `Source::drop`'s `completion.wait()` unbounded
- moq-dev/moq: coordinate any C ABI v2 additions (`carla_bridge_shutdown` / `carla_bridge_source_close` timeout status) tracked in [moq-dev/moq#14349](https://github.com/moq-dev/moq/issues/14349) so both copies of `carla_bridge.h` stay byte-identical

## Related

- [Harden MoqBridge Vulkan device-loss teardown, capability checks, and lost-target reporting](/quest/m0/vulkan-device-loss-and-capability-guards.md) - fixes `Close()`'s `vkDeviceWaitIdle` crash on `VK_ERROR_DEVICE_LOST`
- [Lock down C ABI layout assertions and post-build runtime image smoke check](/quest/m0/bridge-abi-layout-and-runtime-smoke-check.md) - checks the loaded library's ABI version inside the runtime image
