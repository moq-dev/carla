#pragma once

#include "CoreMinimal.h"

enum EPixelFormat
{
  PF_B8G8R8A8,
  PF_FloatRGBA,
};

class FRHITexture
{
public:
  explicit FRHITexture(FIntVector InSize) : Size(InSize) {}
  virtual ~FRHITexture() = default;
  virtual void *GetTextureBaseRHI() = 0;
  FIntVector GetSizeXYZ() const { return Size; }

private:
  FIntVector Size;
};

class FTexture2DRHIRef
{
public:
  FTexture2DRHIRef() = default;
  explicit FTexture2DRHIRef(std::shared_ptr<FRHITexture> InTexture) : Texture(std::move(InTexture)) {}
  operator FRHITexture *() const { return Texture.get(); }

private:
  std::shared_ptr<FRHITexture> Texture;
};

class FDynamicRHI
{
public:
  virtual ~FDynamicRHI() = default;
  virtual const TCHAR *GetName() = 0;
};
extern FDynamicRHI *GDynamicRHI;
