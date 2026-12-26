# [S] Replace virtual IMoqBridgeCamera and leak-on-drop with a concrete RAII handle

## Goal

`plugin/MoqBridge/Public/MoqBridgeCamera.h` exposes a concrete, non-copyable
RAII `FMoqBridgeCamera` handle returned as `TUniquePtr<FMoqBridgeCamera>`
instead of a single-implementation pure-virtual `IMoqBridgeCamera` interface
behind `TSharedPtr<..., ESPMode::ThreadSafe>`, automatically closing on
game-thread destruction and removing `CloseBridge()` boilerplate from
`patches/bridge-camera.patch`.

## Plan

- **Replace `IMoqBridgeCamera` with a concrete pimpl RAII handle (`plugin/MoqBridge/Public/MoqBridgeCamera.h`, `plugin/MoqBridge/Private/MoqBridgeCamera.cpp`)**:
  - Today `IMoqBridgeCamera` is an abstract base class with only one concrete
    implementation and no mock subclasses anywhere in the repository. Exposing
    `TSharedPtr<IMoqBridgeCamera, ESPMode::ThreadSafe>` leaks internal
    render/RHI-lambda refcounting into the public header and forces a manual
    `Close()` contract where dropping a handle on the game thread leaks the
    bridge source, Vulkan images, memory, semaphores, and command pool.
  - Expose `class MOQBRIDGE_API FMoqBridgeCamera` directly in
    `MoqBridgeCamera.h`, non-copyable and non-movable, owning a private
    `TSharedPtr<FState, ESPMode::ThreadSafe> State;` forward-declared pimpl so
    `MoqBridgeCamera.h` still includes no Vulkan or `carla_bridge.h` headers.
  - Keep `static TUniquePtr<FMoqBridgeCamera> Open(const FString &Stream, const UTextureRenderTarget2D &Target, FString &OutError);`
    and non-virtual `Close()`, `IsWanted()`, `GetError()`, `Capture(...)`
    (plus `Fail(const FString &Why)` if `/quest/m0/vulkan-device-loss-and-capability-guards.md`
    has already added it).
  - Move the implementation fields and RHI-thread capture logic into private
    `struct FMoqBridgeCamera::FState`, capturing only `TSharedRef<FState, ESPMode::ThreadSafe>`
    in `ENQUEUE_RENDER_COMMAND` / `EnqueueLambda` so callers never hold a shared
    ref to `FState` and `TSharedFromThis` is removed from the public API.
  - Implement `~FMoqBridgeCamera()` to call `Close()` automatically whenever
    `State` is still open and `IsInGameThread()`; if a handle is ever destroyed
    off the game thread while still open, log an error and mark `State` failed
    without freeing in-flight GPU objects (preserving memory safety against any
    queued RHI lambdas holding `State`).
  - Let `Open()` construct `TUniquePtr<FMoqBridgeCamera>` and rely on
    `~FMoqBridgeCamera()` RAII to tear down partial `Init()` state on failure
    instead of calling `Camera->Close()` manually.
- **Simplify `ASceneCaptureCamera` (`patches/bridge-camera.patch`)**:
  - Include `MoqBridgeCamera.h` directly in `SceneCaptureCamera.h` (rather than
    only forward-declaring `FMoqBridgeCamera`), because `TUniquePtr` requires
    the complete type wherever `~ASceneCaptureCamera()` or Unreal's generated
    `SceneCaptureCamera.gen.cpp` constructors instantiate its deleter;
    `MoqBridgeCamera.h` pulls in only `CoreMinimal.h` and zero Vulkan/bridge
    headers.
  - Replace `TSharedPtr<IMoqBridgeCamera, ESPMode::ThreadSafe> Bridge;` with
    `TUniquePtr<FMoqBridgeCamera> Bridge;` in `SceneCaptureCamera.h` and
    `SceneCaptureCamera.cpp`.
  - Delete `ASceneCaptureCamera::CloseBridge()`: `Bridge.Reset()` in
    `EndPlay()`, `UpdateExternalConsumer()`, and `PostPhysTick()` now closes
    deterministically via `~FMoqBridgeCamera()`.
- **Update mock Unreal core and offline tests (`tests/plugin/`)**:
  - Add a minimal `template <typename T> using TUniquePtr = std::unique_ptr<T>;`
    alias in `tests/plugin/unreal/CoreMinimal.h` (matching Unreal's `Reset()`
    and boolean conversion used in `ASceneCaptureCamera`, or a tiny wrapper
    providing `.Reset()` / `.IsValid()` if needed).
  - Update `tests/plugin/plugin.test.cpp` to hold `TUniquePtr<FMoqBridgeCamera>`,
    replace `FreesNothingWhenDroppedWithoutClose` with tests verifying that
    dropping a live camera on the game thread closes cleanly with zero leaked
    GPU objects or open bridge sources, and that dropping off the game thread
    reports failure safely without use-after-free.

Public API: replaces internal plugin header `IMoqBridgeCamera` with concrete
`FMoqBridgeCamera` (`plugin/MoqBridge/Public/MoqBridgeCamera.h`, consumed only
by `patches/bridge-camera.patch`). C ABI / wire: unchanged.

## Related

- [Harden MoqBridge Vulkan device-loss teardown, capability checks, and lost-target reporting](/quest/m0/vulkan-device-loss-and-capability-guards.md) - adds `Fail()` to the camera handle and reports a lost render target before closing
- [Collapse MoqBridge 3-submit copy path into one atomic Vulkan submission](/quest/m2/atomic-single-submit-vulkan-copy.md) - simplifies the internal Vulkan submission path inside `FState`
