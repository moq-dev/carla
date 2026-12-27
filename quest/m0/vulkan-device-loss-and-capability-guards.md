# [S] Fix MoqBridge device-loss teardown and lost-target reporting

## Goal

`plugin/MoqBridge` and `patches/bridge-camera.patch` tear down without crashing
on `VK_ERROR_DEVICE_LOST`, report a lost `CaptureRenderTarget` to the bridge so
the worker fails cleanly instead of stalling, and guard against a zero
`driverUUID` or null active command buffer.

## Plan

- **Safe `bUnsignaledCopy` teardown (`plugin/MoqBridge/Private/MoqBridgeCamera.cpp`)**:
  - Replace `Device->WaitUntilIdle()` in `FMoqBridgeCamera::Close()`
    (`MoqBridgeCamera.cpp:314-318`) with a direct `VulkanRHI::vkDeviceWaitIdle(Handle)`
    call. UE4.26's `FVulkanDevice::WaitUntilIdle()` wraps `vkDeviceWaitIdle` in
    `VERIFYVULKANRESULT`, which calls `UE_LOG(LogVulkanRHI, Fatal, ...)` on
    `VK_ERROR_DEVICE_LOST` — contradicting `Close()`'s `WaitForCopy()` loop right
    below (`MoqBridgeCamera.cpp:321-334`), which treats `VK_ERROR_DEVICE_LOST` as
    idle and freeable.
  - Treat `VK_SUCCESS` and `VK_ERROR_DEVICE_LOST` from `vkDeviceWaitIdle(Handle)`
    as safe to proceed with slot and `Pool` destruction. On any other `VkResult`,
    log the error, set `bLeaked = true`, and skip destroying all slots and `Pool`
    because `WaitForCopy()` only waits on the prior `Slot.Signaled` value and
    cannot prove the unsignaled copy finished.
- **Report lost render target to bridge (`plugin/MoqBridge/Public/MoqBridgeCamera.h`, `plugin/MoqBridge/Private/MoqBridgeCamera.cpp`, `patches/bridge-camera.patch`)**:
  - Add `virtual void Fail(const FString &Why) = 0;` to `IMoqBridgeCamera`,
    exposing the existing idempotent `FMoqBridgeCamera::Fail` (chosen over an
    optional reason on `Close()` or making `Capture()` take a pointer so
    `Close()` stays single-purpose and `Fail()` mirrors `carla_bridge_source_fail`),
    and guard `Source != nullptr` inside `Fail()` so a post-`Close()` call is a
    safe no-op.
  - In `ASceneCaptureCamera::PostPhysTick()` (`patches/bridge-camera.patch:220-225`),
    call `Bridge->Fail(TEXT("the camera lost its render target"))` before
    `CloseBridge()` when `CaptureRenderTarget == nullptr`, so the bridge emits
    `Event::Error` instead of detaching silently and leaving the worker stalled.
- **One-line UUID and null-command-buffer guards (`plugin/MoqBridge/Private/MoqBridgeCamera.cpp`)**:
  - In `FMoqBridgeCamera::Init()` (`MoqBridgeCamera.cpp:238-244`), reject an
    all-zero `Ids.driverUUID` alongside `Ids.deviceUUID` (both are required by
    `include/carla_bridge.h`).
  - In `FMoqBridgeCamera::Submit()` (`MoqBridgeCamera.cpp:650`), check
    `CmdBuffer == nullptr` after `CmdBuffer = Manager->GetActiveCmdBuffer();`
    before calling `CmdBuffer->HasBegun()`.
- **Scope boundary (intentional non-goals)**:
  - Do not add headless Vulkan capability pre-probing
    (`vkGetPhysicalDeviceImageFormatProperties2KHR`,
    `vkGetPhysicalDeviceExternalSemaphorePropertiesKHR`, extra instance
    extensions), redundant `vkGetPhysicalDeviceProperties` startup logging
    (UE4's `LogVulkanRHI` already logs GPU/driver info), per-frame format/sample
    checks (`Open()` already validates `PF_B8G8R8A8`), or empty
    `-moq-bridge-library=` checks (an empty path is still refused at the
    `carla_bridge_abi_version` symbol check at `MoqBridgeCamera.cpp:96`).
    `FDeviceApi::Load` and `CreateSlot` already refuse unsupported devices on
    this NVIDIA-only demo.
- **Minimal offline mock-RHI tests (`tests/plugin/`)**:
  - Add only the minimal mock hooks needed to cover these four fixes
    (`VulkanRHI::vkDeviceWaitIdle` and null `GetActiveCmdBuffer()` in
    `tests/plugin/unreal/VulkanRHIPrivate.h` and `tests/plugin/gpu.{h,cpp}`) —
    do not expand the synthetic UE4/Vulkan mock beyond these regressions.
  - Add tests in `tests/plugin/plugin.test.cpp` covering `bUnsignaledCopy`
    teardown on `VK_SUCCESS`, `VK_ERROR_DEVICE_LOST`, and another `VkResult`
    (verifying safe slot and pool leaking), `IMoqBridgeCamera::Fail()` before
    and after `Close()`, zero `driverUUID` refusal, and null
    `GetActiveCmdBuffer()` refusal.

Public API: `IMoqBridgeCamera::Fail` (internal plugin header only). C ABI /
wire: unchanged.
