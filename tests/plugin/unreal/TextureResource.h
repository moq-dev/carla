#pragma once

#include "RHI.h"

class FTextureRenderTargetResource
{
public:
  const FTexture2DRHIRef &GetRenderTargetTexture() const { return Texture; }

  FTexture2DRHIRef Texture;
};
