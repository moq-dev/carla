# [M] Harden MoqBridge Vulkan RHI sync, bounds, and teardown

## Goal

`MoqBridgeCamera`, `bridge-camera.patch`, and `engine-timeline-semaphore.patch`
eliminate Vulkan queue-sync hazards, unchecked null/bounds/dimension accesses,
non-wanted capture races, and unbounded teardown waits.

## Plan

Settled in the 2026-12-25 audit (maintainer authorized decisions):

- **Unreal Vulkan queue & command-buffer synchronization**
  (`plugin/MoqBridge/Private/MoqBridgeCamera.cpp`):
  - Stop calling raw `VulkanRHI::vkQueueSubmit` on `Device->GetGraphicsQueue()->GetHandle()`
    without holding `FVulkanQueue`'s lock; synchronize queue submissions with
    Unreal's queue object so concurrent UE4 submissions cannot race or
    interleave between `Reacquire`, `SubmitActiveCmdBuffer()`, and the timeline
    signal.
  - When swapping out Unreal's active command buffer after recording the copy
    (`Manager->SubmitActiveCmdBuffer()` / `PrepareForNewActiveCommandBuffer()`),
    reset `Context`'s cached `PendingGfxState` / `PendingComputeState` (or go
    through `FVulkanCommandListContextImmediate`'s submission path) so
    subsequent UE4 draws/dispatches on the fresh `VkCommandBuffer` do not reuse
    stale pipeline or descriptor bindings.
- **Bounds, null, and dimension guards**
  (`plugin/MoqBridge/Private/MoqBridgeCamera.cpp`, `patches/bridge-camera.patch`):
  - Store `SlotWidth` and `SlotHeight` on `FMoqBridgeCamera`; reject
    non-positive `Target.SizeX` / `Target.SizeY` in `Open()` and fail/abandon
    if `Texture->GetSizeXYZ()` differs from the slot dimensions before
    `vkCmdCopyImage`.
  - Null-check `Texture` (`Resource->GetRenderTargetTexture()`),
    `FVulkanTextureBase::Cast(Texture)`, `Manager`, and `CmdBuffer`; distinguish
    a non-begun `CmdBuffer` from being inside a render pass.
  - Bounds-check `Acquired.slot < uint32(Slots.Num())` (unchecked in Shipping
    `TArray::operator[]`) and reject unknown `Acquired.previous` enum values
    instead of silently falling into the non-fresh wait path.
  - Null-check `CaptureRenderTarget` before dereferencing in
    `ASceneCaptureCamera::BeginPlay()` and `PostPhysTick()`, clamp/guard
    `Seconds >= 0.0` before casting to `uint64`, and require `Bridge->IsWanted()`
    and `!GetEpisode().GetSettings().bNoRenderingMode` in `PostPhysTick()` so
    neither a rogue `sensor.listen()` client nor a parking race triggers
    captures against an unrendered `VK_IMAGE_LAYOUT_UNDEFINED` target.
- **Feature query & teardown safety**
  (`patches/engine-timeline-semaphore.patch`, `plugin/MoqBridge/Private/MoqBridgeCamera.cpp`):
  - Query `VkPhysicalDeviceTimelineSemaphoreFeaturesKHR` via
    `vkGetPhysicalDeviceFeatures2` before chaining `timelineSemaphore = VK_TRUE`
    in `FVulkanDevice::CreateDevice`, and reject an all-zero `deviceUUID` in
    `FMoqBridgeCamera::Init()`.
  - Replace `UINT64_MAX` in `~FMoqBridgeCamera()`'s `WaitSemaphores` call with
    a bounded timeout (e.g. 5 s, logging an error on timeout/device-loss) so
    `EndPlay` cannot hang past systemd's stop timeout.
  - Add an explicit game-thread `Close()` on `IMoqBridgeCamera` (or make
    `bUnsignaledCopy` / `Slot.Signaled` safe and enforce explicit teardown)
    rather than relying on `check(IsInGameThread())` (compiled out in Shipping)
    inside a `TSharedPtr` destructor captured by RHI lambdas.

Public API: `IMoqBridgeCamera` (internal plugin header only). Wire / C ABI:
unchanged (ABI version handshake is tracked separately so this lands without
blocking on `moq-dev/moq`).

## Related

- [Add offline C/C++ ABI checks and mock-RHI plugin tests to CI](/quest/m0/offline-plugin-tests.md) - exercises these guards offline
- [Add runtime ABI version check to carla_bridge.h and MoqBridge](/quest/m0/bridge-abi-version.md) - adds runtime C ABI checking in `LoadApi`
