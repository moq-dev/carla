#pragma once

#include "TextureResource.h"

class UTextureRenderTarget2D
{
public:
  EPixelFormat GetFormat() const { return Format; }
  FTextureRenderTargetResource *GameThread_GetRenderTargetResource() { return Resource; }

  int32 SizeX = 0;
  int32 SizeY = 0;
  EPixelFormat Format = PF_B8G8R8A8;
  FTextureRenderTargetResource *Resource = nullptr;
};
