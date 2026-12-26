# [M] Harden MoqBridge Vulkan device-loss teardown, capability checks, and lost-target reporting

## Goal

`plugin/MoqBridge` and `patches/bridge-camera.patch` tear down safely on
`VK_ERROR_DEVICE_LOST` or failed `vkDeviceWaitIdle`, refuse incomplete or
non-exportable headless Vulkan drivers with actionable diagnostics at camera
open, validate per-frame render-target format/sample count and active command
buffers, and report a lost `CaptureRenderTarget` to the bridge so the worker
recovers instead of stalling silently.

## Plan

- **Safe `bUnsignaledCopy` teardown (`plugin/MoqBridge/Private/MoqBridgeCamera.cpp`)**:
  - Replace `Device->WaitUntilIdle()` in `FMoqBridgeCamera::Close()`
    (`MoqBridgeCamera.cpp:365-370`) with a direct `VulkanRHI::vkDeviceWaitIdle(Handle)`
    call. In UE4.26 (`VulkanDevice.cpp`), `FVulkanDevice::WaitUntilIdle()` wraps
    `vkDeviceWaitIdle` in `VERIFYVULKANRESULT`, which calls
    `UE_LOG(LogVulkanRHI, Fatal, ...)` on `VK_ERROR_DEVICE_LOST` — contradicting
    `WaitForCopy()` (`MoqBridgeCamera.cpp:375-386`), which treats
    `VK_ERROR_DEVICE_LOST` as idle and freeable.
  - Check the `VkResult` returned by `vkDeviceWaitIdle(Handle)`: treat
    `VK_SUCCESS` and `VK_ERROR_DEVICE_LOST` as safe to proceed with slot
    destruction; on any other `VkResult`, log the error, set `bLeaked = true`,
    and skip destroying all slots and `Pool` because `WaitForCopy()` only waits
    on the prior `Slot.Signaled` value and cannot prove the unsignaled copy
    finished.
- **Headless Vulkan driver/ICD capability checks (`plugin/MoqBridge/Private/MoqBridgeCamera.cpp`)**:
  - In `FMoqBridgeCamera::Init()` (`MoqBridgeCamera.cpp:265-272`), reject an
    all-zero `Ids.driverUUID` alongside `Ids.deviceUUID`. Both `include/carla_bridge.h`
    and `moq-dev/moq`'s `rs/moq-video/src/encode/backend/nvenc.rs` require both
    UUIDs to match; letting a zero `driverUUID` through causes opaque failures
    later at NVENC probe.
  - Query `vkGetPhysicalDeviceProperties` on init and log `deviceName`,
    `vendorID`, `deviceType`, `apiVersion`, and `driverVersion` once so broken
    CDI mounts or fallback to Mesa `llvmpipe` are immediately visible in
    container logs.
  - Before allocating slots in `Init()` / `CreateSlot()`, query
    `vkGetPhysicalDeviceImageFormatProperties2KHR` (with
    `VkPhysicalDeviceExternalImageFormatInfo` for
    `VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT` and `VK_FORMAT_B8G8R8A8_UNORM`,
    `TRANSFER_DST | SAMPLED | STORAGE`, `OPTIMAL` tiling) to verify
    `VK_EXTERNAL_MEMORY_FEATURE_EXPORTABLE_BIT`, and query
    `vkGetPhysicalDeviceExternalSemaphorePropertiesKHR` (with
    `VkSemaphoreTypeCreateInfoKHR` `VK_SEMAPHORE_TYPE_TIMELINE_KHR` and
    `VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_FD_BIT`) to verify
    `VK_EXTERNAL_SEMAPHORE_FEATURE_EXPORTABLE_BIT`. Refuse unsupported devices
    with an explicit message naming the Vulkan device rather than failing mid-slot
    with a numeric `VkResult`.
- **Per-frame & CLI input guards (`plugin/MoqBridge/Private/MoqBridgeCamera.cpp`)**:
  - In `LoadApi()` (`MoqBridgeCamera.cpp:80-84`), treat an empty
    `-moq-bridge-library=` value as refused (matching `MoqBridge::GetSocket`'s
    `!Out.IsEmpty()` check in `MoqBridgeSettings.h`) instead of calling
    `dlopen("", ...)`.
  - In `FMoqBridgeCamera::Copy()` (`MoqBridgeCamera.cpp:587-600`), verify
    `Texture->GetFormat() == PF_B8G8R8A8` and `Texture->GetNumSamples() == 1`
    before `vkCmdCopyImage` (an MSAA source into a 1-sample slot image violates
    `VUID-vkCmdCopyImage-srcImage-00136`).
  - In `FMoqBridgeCamera::Submit()` (`MoqBridgeCamera.cpp:663`), re-check
    `CmdBuffer != nullptr` after `CmdBuffer = Manager->GetActiveCmdBuffer();`
    before calling `CmdBuffer->HasBegun()`.
- **Report lost render target to bridge (`plugin/MoqBridge/Public/MoqBridgeCamera.h`, `plugin/MoqBridge/Private/MoqBridgeCamera.cpp`, `patches/bridge-camera.patch`)**:
  - Add `virtual void Fail(const FString &Why) = 0;` to `IMoqBridgeCamera`
    (delegating to `FMoqBridgeCamera::Fail`, which is idempotent and calls
    `carla_bridge_source_fail`).
  - In `ASceneCaptureCamera::PostPhysTick()` (`patches/bridge-camera.patch:142-147`),
    call `Bridge->Fail(TEXT("the camera lost its render target"))` before
    `CloseBridge()` when `CaptureRenderTarget == nullptr`. Otherwise
    `CloseBridge()` only triggers `Stream::detach` without `Event::Error`,
    leaving the worker running with a silently dead video stream.
- **Offline mock-RHI tests (`tests/plugin/`)**:
  - Extend `tests/plugin/unreal/VulkanRHIPrivate.h`, `tests/plugin/gpu.{h,cpp}`,
    and `tests/plugin/plugin.test.cpp` to model `vkDeviceWaitIdle`,
    `vkGetPhysicalDeviceProperties`,
    `vkGetPhysicalDeviceImageFormatProperties2KHR`,
    `vkGetPhysicalDeviceExternalSemaphorePropertiesKHR`, `GetFormat()`,
    `GetNumSamples()`, and `GetActiveCmdBuffer() == nullptr`.
  - Add offline unit tests covering `bUnsignaledCopy` teardown on `VK_SUCCESS`,
    `VK_ERROR_DEVICE_LOST`, and a non-device-lost error (verifying safe slot and
    pool leaking), zero `driverUUID` refusal, non-exportable image/semaphore
    refusal, per-frame format/MSAA/null-active-command-buffer refusals, empty
    `-moq-bridge-library=`, and `IMoqBridgeCamera::Fail()` before `Close()`.

Public API: `IMoqBridgeCamera::Fail` (internal plugin header only). C ABI /
wire: unchanged.

## Related

- [Lock down C ABI layout assertions and post-build runtime image smoke check](/quest/m0/bridge-abi-layout-and-runtime-smoke-check.md) - verifies ABI and runtime loader contracts offline
- [Coordinate clean bridge shutdown and device-loss simulator exit](/quest/m1/simulator-lifecycle-and-bridge-shutdown.md) - settles whether `VK_ERROR_DEVICE_LOST` terminates the simulator non-zero
