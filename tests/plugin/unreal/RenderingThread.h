#pragma once

#include "CoreMinimal.h"

class FRHICommandListImmediate
{
public:
  /// Queue `Command` for the RHI thread.
  void EnqueueLambda(std::function<void(FRHICommandListImmediate &)> Command);
};

void MockEnqueueRenderCommand(std::function<void(FRHICommandListImmediate &)> Command);
#define ENQUEUE_RENDER_COMMAND(Name) MockEnqueueRenderCommand

/// Run every queued render command, then everything those queued for the RHI
/// thread. Nothing queued runs before this.
void FlushRenderingCommands();
