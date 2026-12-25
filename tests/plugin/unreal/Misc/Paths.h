#pragma once

#include "CoreMinimal.h"

struct FPaths
{
  static FString Combine(const TCHAR *A, const TCHAR *B) { return FString::Printf(TEXT("%s/%s"), A, B); }
};
