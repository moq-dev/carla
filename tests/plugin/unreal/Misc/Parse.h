#pragma once

#include "CoreMinimal.h"

struct FParse
{
  /// The value after `Match`, up to a separator. The engine's quoting is not
  /// modeled.
  static bool Value(const TCHAR *Stream, const TCHAR *Match, FString &Out);
};
