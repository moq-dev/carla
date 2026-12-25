#pragma once

#include "CoreMinimal.h"

/// What FCommandLine::Get returns.
extern FString GMockCommandLine;

struct FCommandLine
{
  static const TCHAR *Get();
};
