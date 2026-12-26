# [M] Collapse MoqBridge 3-submit copy path into one atomic Vulkan submission

## Goal

`plugin/MoqBridge` flushes Unreal's active command buffer and submits each
camera copy in a single atomic `vkQueueSubmit` carrying its timeline wait,
reacquire/copy/release barriers, and timeline signal together — eliminating
prerecorded `SIMULTANEOUS_USE` reacquire command buffers, raw command injection
into Unreal's private `FVulkanCmdBuffer`, `ECopy::Broken`, `bUnsignaledCopy`,
and `Close()`'s `vkDeviceWaitIdle` fallback, so a frame's own flushed capture
no longer waits on its slot's timeline semaphore and unsignaled copies are
unrepresentable.

## Plan

- **Why standalone atomic submit instead of 3-submit Unreal-buffer injection or patching `FVulkanQueue`**:
  - Today `FMoqBridgeCamera::Submit()` runs three submissions per reused frame:
    1. a raw `vkQueueSubmit` waiting on `Slot.Timeline >= Acquired.wait` to run
       a prerecorded `VK_COMMAND_BUFFER_USAGE_SIMULTANEOUS_USE_BIT`
       `Slot.Reacquire` command buffer (which forces this frame's scene capture
       rendering in `CmdBuffer` to wait behind the encoder),
    2. raw barriers and `vkCmdCopyImage` injected directly into Unreal's
       private `CmdBuffer->GetHandle()` and flushed via
       `Manager->SubmitActiveCmdBuffer()` with no timeline signal, and
    3. an empty `vkQueueSubmit` signaling `Slot.Timeline = Acquired.ready`.
  - Splitting submission 2 and 3 makes "copy queued without its timeline signal"
    possible, forcing `enum class ECopy { Queued, Refused, Broken }`,
    `bUnsignaledCopy`, and a device-wide wait in `Close()`.
  - Patching UE4.26's private `FVulkanQueue::Submit` to accept timeline
    semaphore values would widen the private Epic engine patch surface and
    couple the plugin even more tightly to Unreal internals. Submitting one
    standalone bridge copy command buffer after Unreal's flush keeps the engine
    patch untouched, reduces reused frames from three queue submissions to two,
    and makes unsignaled copies structurally unrepresentable.
- **Bounded recycled command buffers on `Pool` (`plugin/MoqBridge/Private/MoqBridgeCamera.cpp`)**:
  - Load `PFN_vkGetSemaphoreCounterValueKHR` (`vkGetSemaphoreCounterValueKHR`,
    from the `VK_KHR_timeline_semaphore` extension already required alongside
    `vkWaitSemaphoresKHR`) in `FDeviceApi::Load()`.
  - Create `Pool` with `VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT` and
    delete `FSlot::Reacquire` and its prerecorded command-buffer allocation and
    recording from `CreateSlot()`.
  - Keep a small bounded recycler on the camera (`FreeCmds` plus `PendingCmds`
    holding `{VkCommandBuffer Cmd, VkSemaphore Timeline, uint64_t Ready}`):
    - At the start of `Copy()`, before calling `Api.Acquire()`, poll
      `PendingCmds` non-blockingly with `vkGetSemaphoreCounterValueKHR`
      (failing the camera if the query itself errors) and move any buffer whose
      timeline has reached `Ready` onto `FreeCmds`.
    - If `FreeCmds` is empty and total allocated buffers have reached the
      bounded ceiling (such as `SLOTS * 4`) during a burst of skipped frames
      while the GPU lags, drop this picture before calling `Api.Acquire()`
      without calling `Fail()` (matching busy-slot frame drops so the camera
      survives transient GPU backlogs with no wasted acquire/cancel round
      trip).
    - Inside `Submit()`, pop from `FreeCmds` (calling `vkResetCommandBuffer`)
      or allocate a fresh command buffer from `Pool`.
- **Single atomic wait+copy+signal `Submit()` (`plugin/MoqBridge/Private/MoqBridgeCamera.cpp`)**:
  - Under `CmdBuffer->GetOwner()->GetCS()`, keep all existing precondition
    checks (`Acquired.previous`, non-null active `CmdBuffer`, `HasBegun()`,
    `IsOutsideRenderPass()`, single tracked `Target` layout from
    `Context.GetLayoutManager().GetFullLayout(Target)`).
  - Record the entire per-frame sequence into the acquired `ONE_TIME_SUBMIT`
    command buffer before touching Unreal's queue:
    - when `!bFresh`, the `Ownership(Slot.Image, VK_QUEUE_FAMILY_EXTERNAL, Family, 0, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT)` acquire barrier,
    - the `Before[]` barrier transitioning `Target` (`Layout -> TRANSFER_SRC_OPTIMAL`)
      and `Slot.Image` (`UNDEFINED` or `GENERAL -> TRANSFER_DST_OPTIMAL`),
    - `vkCmdCopyImage` from `Target` to `Slot.Image`,
    - the `After[]` barrier restoring `Target` to `Layout` and transitioning
      `Slot.Image` to `GENERAL`,
    - the `Release` ownership barrier (`Family -> VK_QUEUE_FAMILY_EXTERNAL`,
      `GENERAL -> GENERAL`),
    - `vkEndCommandBuffer`.
    On any allocation/reset/record error, return any allocated buffer to
    `FreeCmds` and return `false` (`Abandon` via `Api.Cancel`) with nothing
    queued.
  - Flush Unreal's active command buffer (`Manager->SubmitActiveCmdBuffer()`,
    `Manager->PrepareForNewActiveCommandBuffer()`,
    `Context.GetPendingGfxState()->Reset()`,
    `Context.GetPendingComputeState()->Reset()`) so this frame's own capture
    submission executes ahead of the slot's timeline wait.
  - Submit the recorded copy command buffer in one `vkQueueSubmit` on `Queue`
    with `VkTimelineSemaphoreSubmitInfoKHR` carrying both the wait (when
    `!bFresh`, `Slot.Timeline >= Acquired.wait` at
    `VK_PIPELINE_STAGE_ALL_COMMANDS_BIT`) and the signal
    (`Slot.Timeline = Acquired.ready`).
    - If `vkQueueSubmit` fails, push the command buffer back onto `FreeCmds`
      and return `false`: zero GPU work was queued for `Slot`, so `Copy()`
      cleanly cancels the slot (`Api.Cancel`) and fails.
    - If `vkQueueSubmit` succeeds, update `Slot.Signaled = Acquired.ready`,
      append `{Cmd, Slot.Timeline, Acquired.ready}` to `PendingCmds`, and
      return `true`.
- **Delete split-brain state and dead RHI hooks**:
  - Replace `enum class ECopy` with `bool Submit(...)`.
  - Delete `bUnsignaledCopy` and the `vkDeviceWaitIdle` / `Device->WaitUntilIdle()`
    branch in `Close()`. Every submitted `PendingCmd` signals a value
    `<= Slot.Signaled` on its slot's timeline, so `Close()`'s per-slot
    `WaitForCopy(Slot)` loop covers every pending command buffer in `Pool` (and
    `bLeaked` continues to skip `vkDestroyCommandPool` if any slot wait fails
    with a non-device-lost error).
  - Stop calling `CmdBuffer->GetHandle()`.
- **Update mock GPU, offline tests, and docs (`tests/plugin/`, `README.md`)**:
  - Model `vkGetSemaphoreCounterValueKHR`, `vkResetCommandBuffer`,
    `VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT`, and
    `VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT` in `MockVulkan.h`,
    `VulkanRHIPrivate.h`, and `gpu.{h,cpp}` (validating that this frame's own
    flushed capture batch precedes the copy batch with no timeline wait of its
    own, and that the copy batch carries wait, reacquire/copy/release commands,
    and signal atomically).
  - Replace `StopsWhenTheSignalIsNotQueued` with tests verifying failed
    `vkQueueSubmit` cancels the slot with zero in-flight GPU work, command
    buffers recycle cleanly across encoded/skipped/interleaved traffic,
    hitting the bounded command-buffer ceiling drops the frame before
    `Api.Acquire()` without stopping the camera (so `SurvivesAnyInterleaving`
    stays green under heavy skip bursts), and `Close()` still leaks `Pool`
    safely when `WaitForCopy` times out.
  - Update `README.md` (`The patches`) to describe the flushed capture plus
    single atomic wait/reacquire/copy/release/signal submission instead of the
    removed three-submission Unreal-command-buffer injection design.

Public API: none. C ABI / wire: unchanged.

## Related

- [Harden MoqBridge Vulkan device-loss teardown, capability checks, and lost-target reporting](/quest/m0/vulkan-device-loss-and-capability-guards.md) - fixes `Close()`'s `WaitUntilIdle` crash on `bUnsignaledCopy` and adds capability/per-frame guards that this refactor preserves while eliminating `bUnsignaledCopy`
- [Replace virtual IMoqBridgeCamera and leak-on-drop with a concrete RAII handle](/quest/m2/raii-moq-bridge-camera-handle.md) - simplifies the outer camera handle independently
