# GPU bridge safety, CI checks, and build velocity

## Goal

Harden the Unreal Vulkan/FFI bridge boundary, add offline C/C++ and mock-RHI CI
checks, and cut incremental build times by caching CARLA stages and adding a
bridge-only fast path.
