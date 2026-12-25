#pragma once

#include "CoreMinimal.h"

/// The device extensions asked for so far.
extern std::vector<std::string> GMockDeviceExtensions;

namespace VulkanRHIBridge
{
  void AddEnabledDeviceExtensionsAndLayers(const TArray<const ANSICHAR *> &Extensions, const TArray<const ANSICHAR *> &Layers);
}
