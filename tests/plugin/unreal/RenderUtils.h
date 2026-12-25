#pragma once

#include "RHI.h"

inline const TCHAR *GetPixelFormatString(EPixelFormat Format)
{
  return Format == PF_B8G8R8A8 ? TEXT("PF_B8G8R8A8") : TEXT("PF_FloatRGBA");
}
