# Vision

The state of the art for real-time robotics and teleop is basically Google Meet
over a bad link, and it is miserable. `moq-dev/carla` powers MoQ's current
public proof that one connection carries multi-camera GPU video on demand, live
telemetry, and low-latency control—fanned out to browsers without a GPU per
viewer.

Long term, this repo is a stepping stone: fold it into `moq-dev/demos`, archive
`moq-dev/carla`, and replace CARLA/UE4.26 with a better, faster open-source
robotics demo covering **drones, robots, and cars**.

## North Star

- **A better, faster demo: drones, robots, and cars.** Replace the Epic-gated,
  glibc-2.31, NVIDIA-only UE4.26 stack with a fast, open-source 3D or
  world-model sim anyone can run on any GPU—flying drones, driving cars, and
  piloting robots in one live world.
- **Arcade-instant browser teleop.** Open a page, watch live autonomous vehicles
  on a map, click into sub-second 720p video, and take control with WASD or a
  steering wheel—alongside strangers in blended **anarchy** mode with live
  per-driver inputs on screen.
- **Give agents eyes and hands on the same tracks.** AI agents and vision
  policies subscribe to the same camera and telemetry tracks humans watch, pilot
  with or against humans, and hand control back and forth over MoQ.
- **Lossy live, pristine time-travel replay.** Cameras, pose, collisions, and
  inputs share one timeline: live operators skip stale frames while archives and
  AI pipelines scrub and replay every millisecond.
- **Zero-copy, vendor-free GPU capture.** Pixels stay on the GPU via Vulkan
  images and timeline semaphores straight into `moq-video`'s encoder, while
  unwatched cameras and idle worlds sleep. Push multi-vendor GPU capture
  (NVENC, AMD Vulkan Video, H.264/H.265, Vulkan/DMA-BUF) upstream into
  `moq-dev/moq` instead of CARLA-only glue.

## Repo Fate

- **Fold into `moq-dev/demos` and archive.** Move `patches/`, `plugin/MoqBridge/`,
  and the build scripts into `moq-dev/demos` beside `carla`, `boy`, and `world`
  to end the duplicated `include/carla_bridge.h` tax and retire `moq-dev/carla`.

## Anti-Goals

- **No new investment or over-hardening in CARLA / UE4.26.** This repo is in
  appliance mode until folded into `moq-dev/demos` and replaced. Stop polishing
  bash glue, preflight heuristics, and speculative recovery; touch it only to
  keep the demo healthy, track `moq`, or fix real GPU bugs.
- **No speculative UE4/Vulkan mock growth.** `tests/plugin/` already outweighs
  the plugin and patches combined and cannot prove real UE4 builds or driver
  behavior. Add only the minimal mock declarations and regression cases a real
  plugin fix needs to compile; verify real changes on a real GPU.
- **No CPU fallback, no idle burn.** Never fall back to `FPixelReader` CPU
  readbacks or burn GPU/CPU with zero subscribers.
- **No CARLA 0.10 / UE5 rabbit hole.** A heavier Epic-gated Unreal fork moves
  backward from replacing CARLA with a faster drones/robots/cars demo.
- **Keep boundaries crisp.** Generic GPU/media primitives belong in
  `moq-dev/moq`; production robotics products live outside this repo.
