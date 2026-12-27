// One CARLA camera feeding the demo's GPU video bridge (moq's demo/carla/bridge).
//
// The bridge library is loaded at runtime and listens on the socket named by
// `-moq-bridge-socket=`. Each frame the camera's render target is copied on
// Unreal's own Vulkan queue into an exportable image that the bridge's encoder
// imports on the same device, converts, scales, and encodes. Pixels never
// leave the GPU, and there is no CPU path: a failure stops the camera, and the
// bridge reports it to the worker.

#pragma once

#include "CoreMinimal.h"

class UTextureRenderTarget2D;

class MOQBRIDGE_API IMoqBridgeCamera
{
public:
  /// Register `Target`'s camera as a source of `Stream` (the worker's
  /// broadcast, e.g. "truck1/front") and allocate its slots on Unreal's
  /// device. Game thread, once the render target is initialized. Null with
  /// `OutError` set on failure.
  static TSharedPtr<IMoqBridgeCamera, ESPMode::ThreadSafe> Open(
      const FString &Stream,
      const UTextureRenderTarget2D &Target,
      FString &OutError);

  /// Frees nothing: call `Close` first, or the source and its slots leak.
  virtual ~IMoqBridgeCamera() = default;

  /// Flush the captures still queued, close the source, which waits for the
  /// encoders, then wait for each slot's last copy and free it. A copy that
  /// never finishes leaks its slot instead. Game thread. The camera then wants
  /// and captures nothing, and closing it again does nothing.
  virtual void Close() = 0;

  /// Stop the source and report `Why` to the worker. Idempotent, and safe
  /// after `Close`.
  virtual void Fail(const FString &Why) = 0;

  /// Whether the bridge wants this camera's pictures now: render only if so.
  /// False once the camera has failed or closed. Game thread.
  virtual bool IsWanted() const = 0;

  /// Why the camera stopped, or empty while it works.
  virtual FString GetError() const = 0;

  /// Copy `Target` into a free slot and hand it to the encoder, after the
  /// rendering enqueued before this call. Game thread. `TimestampUs` is the
  /// simulation time of the picture.
  virtual void Capture(UTextureRenderTarget2D &Target, uint64 Frame, uint64 TimestampUs) = 0;
};
