#pragma once

#include "CoreMinimal.h"

/// What FPlatformProcess::BaseDir returns: the executable's directory.
extern FString GMockBaseDir;

struct FPlatformProcess
{
  static const TCHAR *BaseDir();
};
