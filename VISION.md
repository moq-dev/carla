# Vision

The state of the art for real-time robotics and teleop is basically Google Meet
over a bad link, and it is miserable. `moq-dev/carla` powers MoQ's flagship
public proof that one connection carries multi-camera GPU video on demand, live
telemetry, and low-latency control—fanned out to browsers without a GPU per
viewer.

## North Star

- **Arcade-instant browser teleop.** Open a page, watch live autonomous trucks
  on a map, click into sub-second 720p video, and grab the wheel with WASD or a
  steering wheel—alongside strangers in blended **anarchy** mode with live
  per-driver inputs on screen.
- **Give agents eyes and hands on the same tracks.** AI agents and vision
  policies subscribe to the same camera and telemetry tracks humans watch, drive
  with or against humans, and hand control back and forth over MoQ.
- **Lossy live, pristine time-travel replay.** Cameras, pose, collisions, and
  inputs share one timeline: live operators skip stale frames while archives and
  AI pipelines scrub and replay every millisecond.
- **Zero-copy, vendor-free GPU capture.** Pixels never touch the CPU: Vulkan
  images and timeline semaphores feed `moq-video`'s hardware encoder directly,
  while unwatched cameras and idle worlds sleep. Push external GPU capture
  across vendors (NVENC, AMD Vulkan Video, H.264/H.265) upstream into
  `moq-dev/moq` instead of CARLA-only glue.

## Bold Bets

- **Kill the split-repo tax.** Duplicating `include/carla_bridge.h` and passing
  a `moq` checkout to `build.sh` is temporary friction. Consolidate the app
  demos (`carla`, `boy`, `world`) in `moq-dev/demos`—or fold this builder into
  one home—so CARLA tracks published `moq` packages cleanly.
- **Be willing to outgrow CARLA and UE4.26.** CARLA is recognizable to AV and
  robotics engineers, but UE4.26 is an Epic-gated, glibc-2.31, NVIDIA-only
  cul-de-sac. Don't self-censor replacing it with a lighter open-source 3D or
  world-model sim anyone can `cargo run` on any GPU, or generic Vulkan/DMA-BUF
  capture for *any* simulator or game.

## Anti-Goals

- **No over-hardening a showcase appliance.** This builds one pinned CARLA
  0.9.16 image, not a distribution or build framework. Stop polishing bash
  glue, preflight heuristics, and speculative recovery; touch it only to keep
  the demo healthy, track `moq`, or fix bugs hit on real GPU hardware.
- **No expanding synthetic UE4/Vulkan mocks.** `tests/plugin/` already outweighs
  the plugin and patches combined and cannot prove real UE4 builds or driver
  behavior. Verify real changes on a real GPU instead.
- **No CPU fallback, no idle burn.** Never fall back to `FPixelReader` CPU
  readbacks or burn GPU/CPU with zero subscribers.
- **No CARLA 0.10 / UE5 rabbit hole.** A heavier Epic-gated Unreal fork fixes
  none of the real bottlenecks.
- **Keep boundaries crisp.** Generic GPU/media primitives belong in
  `moq-dev/moq`; production robotics products live outside this repo.
