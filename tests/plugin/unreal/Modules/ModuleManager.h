#pragma once

#include "CoreMinimal.h"

class IModuleInterface
{
public:
  virtual ~IModuleInterface() = default;
  virtual void StartupModule() {}
};

/// What the engine's module manager would load by name.
#define IMPLEMENT_MODULE(Class, Name) \
  std::unique_ptr<IModuleInterface> MockCreateModule_##Name() \
  { \
    return std::unique_ptr<IModuleInterface>(new Class); \
  }
std::unique_ptr<IModuleInterface> MockCreateModule_MoqBridge();
