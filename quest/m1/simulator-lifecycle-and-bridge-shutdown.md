# [S] Coordinate clean bridge shutdown and device-loss simulator exit

## Goal

`CarlaUE4-Linux-Shipping` tears down `libcarla_bridge.so`'s background threads,
Unix socket, and NVENC/CUDA contexts deterministically before `VulkanRHI` /
`exit()` teardown on `SIGTERM`, and recovers cleanly from an unrecoverable
`VK_ERROR_DEVICE_LOST` instead of leaving `carla-sim.service` alive as a zombie
container that crash-loops `carla-worker.service`.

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
- **Unrecoverable `VK_ERROR_DEVICE_LOST` recovery (`plugin/MoqBridge/Private/MoqBridgeCamera.cpp`)**:
  - Once UE4's single `VkDevice` reports `VK_ERROR_DEVICE_LOST` (GPU reset /
    Xid), no new camera on that simulator instance can recover without a
    process restart, yet `carla-sim.service` (`Restart=on-failure`,
    `SuccessExitStatus=143`) stays `active (running)` and `carla-worker.service`
    crash-loops forever against it.
  - If non-zero simulator termination is chosen below: after `Fail()` reports
    the error via `carla_bridge_source_fail` and logs the lost device, request
    non-zero process exit (`FPlatformMisc::RequestExitWithStatus(false, 1)`) so
    systemd restarts `carla-sim.service` on a fresh Vulkan device (never exit
    code `0`, which systemd treats as a clean stop under `Restart=on-failure`).
    Cover this path in `tests/plugin/`.

Public API / C ABI: bumps `CARLA_BRIDGE_ABI_VERSION` to `2u` if
`carla_bridge_shutdown` (and/or `carla_bridge_source_close` status) is added,
coordinated with `moq-dev/moq`. Wire: unchanged.

## Waiting

- Maintainer: How should `MoqBridge` tear down `libcarla_bridge.so` on simulator `SIGTERM`?
  - Bump `CARLA_BRIDGE_ABI_VERSION` to `2u` and add `carla_bridge_shutdown()` hooked via `FCoreDelegates::OnPreExit` (Recommended) - deterministically stops bridge threads, drops NVENC/CUDA contexts before `RHIExit()`/`exit()`, unlinks the socket, and lets ABI v2 also carry a bounded-timeout status on `carla_bridge_source_close`
  - Keep C ABI v1 and handle idle encoder release in `moq-dev/moq` alone - avoids a coordinated ABI bump, but leaves listener/read/write threads alive into libc `exit()` DSO teardown and leaves `Source::drop`'s `completion.wait()` unbounded
- Maintainer: When `MoqBridgeCamera` observes `VK_ERROR_DEVICE_LOST`, should it terminate `CarlaUE4-Linux-Shipping` with a non-zero exit code?
  - Request non-zero exit (`RequestExitWithStatus(false, 1)`) after reporting `carla_bridge_source_fail` (Recommended) - triggers `carla-sim.service`'s `Restart=on-failure` automatically so unattended demos recover from GPU resets without crash-looping the worker
  - Leave simulator process alive and rely on an external container health check in `moq-dev/moq` - avoids terminating the simulator if non-bridge CARLA clients are attached, at the cost of manual or external recovery until a health check lands
- moq-dev/moq: coordinate any C ABI v2 additions (`carla_bridge_shutdown` / `carla_bridge_source_close` timeout status) tracked in [moq-dev/moq#14349](https://github.com/moq-dev/moq/issues/14349) so both copies of `carla_bridge.h` stay byte-identical

## Related

- [Harden MoqBridge Vulkan device-loss teardown, capability checks, and lost-target reporting](/quest/m0/vulkan-device-loss-and-capability-guards.md) - fixes `Close()`'s `vkDeviceWaitIdle` crash on `VK_ERROR_DEVICE_LOST`
- [Lock down C ABI layout assertions and post-build runtime image smoke check](/quest/m0/bridge-abi-layout-and-runtime-smoke-check.md) - checks the loaded library's ABI version inside the runtime image
