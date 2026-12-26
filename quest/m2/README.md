# Build pipeline and MoqBridge structural simplification

## Goal

Collapse fragmented build scripts, duplicated pins/manifests, and imperative
source mutations into one declarative build flow, and simplify `plugin/MoqBridge`
and `patches/bridge-camera.patch` so the Vulkan copy lifecycle and camera handle
ownership eliminate split-brain failure and leak-on-drop states by construction.
