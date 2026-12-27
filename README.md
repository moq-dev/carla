> [!WARNING]
> This repository has moved to [moq-dev/demos](https://github.com/moq-dev/demos/tree/main/carla) alongside the CARLA bridge, simulator worker, and web player, and is pending archival. Existing source and patch files remain here for historical reference.

# CARLA with the MoQ GPU video bridge

A source build of the [CARLA](https://carla.org) 0.9.16 simulator for
[moq](https://github.com/moq-dev/moq)'s CARLA teleop demo (`demo/carla`). It
adds an Unreal module that hands each camera's render target to moq's GPU video
bridge without leaving the GPU, and fixes an idle CPU spin in CARLA's RPC
server. The result is a local podman image the demo's simulator runs.

The patches apply to clean CARLA commit
`294096eb1c38eabf246e4f3a9cdab704e33a7f4c` (release 0.9.16) and CARLA's UE4
engine fork at `e9d9e60c85f643e10eeb03f42f61554d18dcb30f`.

```text
├── build.sh                # entry point: the bridge library, CARLA, and the image
├── compile.sh              # the CARLA build, run inside the builder container
├── preflight.sh            # refuses a host that cannot finish the build
├── limits.sh               # sizes the build's memory cap and jobs for the host
├── preflight.test.sh       # offline test for preflight.sh and limits.sh
├── checkout.sh             # fetches one pinned commit
├── sources.sh              # puts a checkout into exactly the build's source state
├── sources.test.sh         # offline test for checkout.sh and sources.sh
├── patches/                # the CARLA and engine patches
├── patches.test.sh         # offline test that the patches parse
├── plugin/MoqBridge/       # the Unreal module that feeds the bridge
├── plugin.test.sh          # offline test for the module and the C ABI header
├── tests/plugin/           # its tests, mock Unreal headers and GPU model
└── include/carla_bridge.h  # the bridge's C ABI, shared with moq
```

## Building

Building needs an x86-64 Linux host, but no GPU:

- `bash`, `git`, `git-lfs`, `gh`, and rootless `podman`.
- 16 GB of RAM or more. The build caps its memory at three quarters of RAM, up
  to 36 GB, and runs fewer compilers on a smaller host, so 64 GB and 12 cores
  build at full speed.
- About 60 GB of disk: 40 GB in `~/.cache/moq-carla-build` and 20 GB of images
  in podman's storage.
- A GitHub account linked to an Epic Games account, since GitHub serves
  `CarlaUnreal/UnrealEngine` to no other. Connect it on Epic's
  [connections page](https://www.epicgames.com/account/connections), accept the
  emailed invitation to the
  [EpicGames organization](https://github.com/orgs/EpicGames/invitation), and
  sign in with `gh auth login`.

`build.sh` checks the tools, engine access, and free disk before it fetches
anything. Give it a moq checkout for the bridge library:

```bash
./build.sh ~/src/moq   # prints the image tag
```

A cold build takes roughly 20 minutes on a 32-core machine, most of it the
Shipping build. Private engine sources and generated binaries are not
distributed here.

Re-running rebuilds only what changed, in `$CARLA_BUILD`
(`~/.cache/moq-carla-build` by default):

- A change to the bridge library alone reuses the compiled CARLA. Pass
  `--bridge-only` to fail instead of compiling CARLA when its inputs changed too.
- A plugin or patch edit recompiles the Unreal modules it touches. CARLA's
  dependencies, LibCarla, and OSM2ODR each rebuild only when their own inputs
  change.
- A new pinned commit in `build.sh` moves the cached checkout in place. Edits
  the build did not make are refused, never compiled or discarded.
- `--force-carla` compiles CARLA regardless, its dependencies from scratch.

## Running

The simulator needs an NVIDIA GPU, the only kind the bridge encodes on:

- 8 GB of VRAM at the default Epic quality, which takes about 5.5 GB. Set
  `CARLA_QUALITY_LEVEL=Low` for CARLA's other quality level on smaller GPUs.
- Driver 535 or newer: the bridge is built against CUDA 12.2 and NVENC API 12.1.
- NVENC with a session for each rendition being watched, so up to four for the
  demo's two trucks. GeForce cards
  [allow 12 at once](https://developer.nvidia.com/video-encode-decode-support-matrix)
  across the whole machine, and fewer on older drivers.

Pass the printed tag to the simulator from the moq checkout:

```bash
CARLA_IMAGE=<tag> just carla server
```

`just carla server` also reads `CARLA_*` settings (including `CARLA_IMAGE` and
`CARLA_QUALITY_LEVEL`) from the same `carla.env` the systemd service uses:
`$CARLA_CONFIG_DIR/carla.env` when set, else
`${XDG_CONFIG_HOME:-~/.config}/moq/carla.env`. A variable already in the
environment wins. Without `CARLA_IMAGE` in either, it pulls the stock CARLA
image, which the worker refuses. moq's
[`demo/carla/README.md`](https://github.com/moq-dev/moq/blob/main/demo/carla/README.md)
covers `carla.env`, the service, the GPU's container setup, and the rest of the
demo.

## Testing

```bash
just ci
```

It runs every offline check, without CARLA, Epic access, or a GPU: ShellCheck,
the `*.test.sh` scripts, and through them the C11 and C++17 header checks and
the plugin tests. It needs [`just`](https://github.com/casey/just), ShellCheck
and a C and C++ compiler with the address and undefined-behavior sanitizers
(`gcc` or `clang`), and takes the last two from nixpkgs when they are missing
and Nix is installed.

Pull requests run no CI, so have Git run it before every push:

```bash
git config core.hooksPath .githooks
```

`./plugin.test.sh <name>` runs only the plugin tests whose name contains
`<name>`. They compile the module's real sources against the mock Unreal
headers in `tests/plugin/unreal`, which declare only what the module uses:
using more of Unreal means adding it there. A modeled GPU and bridge check every
image layout, queue ownership transfer, timeline value and object lifetime. They
cannot show that the module matches the real engine or a driver; only the image
build and a run on the GPU do.

## The shared header

`include/carla_bridge.h` is the C ABI between the plugin here and the bridge
library in moq's `demo/carla/bridge`. The two copies must stay identical:
change both together, with a PR to each repository. `build.sh` refuses to build
when this copy differs from the moq checkout's.

## The patches

`patches/rpc-idle-wait.patch` fixes an idle CPU spin. `FCarlaEngine::OnPreTick`
loops over `Server.RunSome(1u)` until the next synchronous tick cue, and
`carla::rpc::Server::SyncRunFor` resets its Asio context and calls
`run_for(1ms)` with no outstanding work guard. An empty context returns
immediately, so the game thread busy-spins between the worker's ticks. The patch
adds a slice-local [work guard](https://www.boost.org/doc/libs/1_84_0/doc/html/boost_asio/reference/io_context.html)
and `run_one_until`, so an idle slice sleeps until the first RPC arrives or its
time budget ends. It then drops the guard and drains whatever else is queued
within the same budget, so a tick cue starts its frame at once instead of
waiting out the slice. CARLA's RPC suite gains a regression for each part: an
idle slice waits, an RPC wakes it, and a queue of RPCs cannot outlast it.

Measured with `-nullrhi`, stock and patched servers side by side on one host,
process and game-thread CPU from `/proc` jiffies after a 30 s warmup:

| State | Stock process | Stock game thread | Patched process | Patched game thread |
| --- | --- | --- | --- | --- |
| No client, 30 s | 128.5% | 89.6% | 24.9% | 17.6% |
| Rendering parked, 30 s | 126.2% | 87.2% | 26.3% | 18.4% |
| Synchronous 30 ticks/s, 20 s | 100.3% | 99.2% | 3.3% | 2.0% |

Both advanced all 600 synchronous frames. `world.tick()` took 0.48 ms on average
stock and 0.55 ms patched (95th percentile 0.71 and 0.84 ms); waiting out the
whole slice instead took 1.06 ms (1.66 ms). Unreal's own frame caps (`-fps=30`,
`t.MaxFPS 30`) do not bound the idle server: CARLA's loop overrides both.

The GPU video bridge is three pieces on the same revisions:

- `patches/bridge-camera.patch` (CARLA): the `moq_bridge_stream` attribute on
  `sensor.camera.rgb`. Such a camera registers with the bridge at BeginPlay
  (refusing its spawn when it cannot), ticks while the bridge wants it rather
  than while a client listens, and hands its render target to the bridge
  instead of `FPixelReader`. It also lists the MoqBridge module in
  `Carla.uplugin`, loaded at `PostConfigInit`.
- `plugin/MoqBridge` (copied into the Carla plugin with the bridge's C header):
  enables `VK_KHR_external_memory_fd`, `VK_KHR_external_semaphore_fd` and
  `VK_KHR_timeline_semaphore` on Unreal's device when the simulator runs with
  `-moq-bridge-socket=`, allocates exportable slots on it, and records each
  copy into Unreal's active command buffer, restoring the render target's
  tracked layout, followed by an empty submission that signals the slot's
  timeline. The copy releases the slot to `VK_QUEUE_FAMILY_EXTERNAL` for the
  encoder. Before reusing a slot, the plugin submits a prerecorded reacquire
  that waits on the slot's timeline for the value the bridge names: the
  encoder's completion, or the plugin's own last copy when the bridge skipped
  it. All three submissions happen under the lock Unreal's command buffer
  manager submits under. Closing a camera waits up to 5 s for each slot's last
  copy and leaks a slot the GPU never finishes with. It loads
  `libcarla_bridge.so` from beside the executable.
- `patches/engine-timeline-semaphore.patch` (engine): chains the
  timeline-semaphore feature into `FVulkanDevice::CreateDevice` when its
  extension is enabled, which no plugin hook reaches. On a device without the
  feature it drops the extension, and the plugin refuses the device.

The plugin links only inside this build; `plugin.test.sh` tests its sources
offline. moq's `demo/carla/bridge/tests/standin` is a Vulkan stand-in for it,
which tests the bridge on an NVIDIA host without CARLA.

## What the build does

`build.sh` applies `rpc-idle-wait.patch`, `bridge-camera.patch` and the
MoqBridge module to clean CARLA, and `engine-timeline-semaphore.patch` to the
engine, then compiles them with [`compile.sh`](compile.sh) in the
[builder image](builder.Containerfile) as rootless UID 1000. The bridge library
is built first from the moq checkout, in a digest-pinned Debian bullseye Rust
image, because the published CARLA image is Ubuntu 20.04 with glibc 2.31 and
bullseye has the same. The [runtime image](runtime.Containerfile) overlays the
executable, the library and the four configuration files onto the published
image, and the script prints its tag,
`localhost/moq-carla:0.9.16-bridge-<executable>-<library>` with the first 12 hex
of each SHA-256, both also image labels.

Everything it fetches and compiles stays in `~/.cache/moq-carla-build`
(`CARLA_BUILD` overrides it), with a log per run under `logs/`, so a re-run
resumes rather than starting over. A fetch lands in a staging directory renamed
into place only on success, so a failed one (no Epic authorization, a dropped
connection) never blocks the next run. A cached checkout may hold only its
patches, the module and the build's own scripted edits: [`sources.sh`](sources.sh)
refuses anything else rather than compile it into an image labelled as this
build. The build may share its host with a running simulator, so it runs at idle
CPU and I/O priority under a memory cap. [`limits.sh`](limits.sh) sizes the cap
and the compiler jobs from the host's RAM and cores; `BUILD_MEMORY`,
`NINJA_JOBS` and `UE_JOBS` override them.

Unreal compiles the copy of `rpc/Server.h` that `BuildLibCarla.sh --server`
installs into `Plugins/Carla/CarlaDependencies`, not LibCarla's source, so
editing the source alone rebuilds the old behavior. `compile.sh` applies the
patch before that install and fails unless the installed header matches, then
runs the RPC suite, including the patch's regressions.
CARLA reports the version of a `ue4/<release>` branch and otherwise its short
hash, which the worker refuses as a mismatch, so the checkout sits on
`ue4/0.9.16`.

### Step by step

These are the steps `build.sh` and `compile.sh` automate, for anyone adapting
them. The builder is Ubuntu 22.04 with the packages in
[`builder.Containerfile`](builder.Containerfile); the engine installs its own
v17 clang 10.0.1 CentOS 7 SDK, and host clang is not used.

1. Fetch engine dependencies with `Engine/Build/BatchFiles/Linux/GitDependencies.sh --force --exclude=Win32 --exclude=Win64 --exclude=Mac --exclude=Android --exclude=IOS --exclude=TVOS --exclude=HoloLens`. The outer setup script
   combines `--force` with `--prompt` and silently skips dependency fetching.
2. CARLA's libpng 1.6.37 download moved under SourceForge's
   `libpng/libpng16/older-releases/1.6.37/` directory, so that URL is updated in
   `Util/BuildTools/Setup.sh`. Setup runs for Python 3.10, then
   `BuildLibCarla.sh --server --release` and `BuildOSM2ODR.sh --build`.
3. Chrono, ROS2, PyTorch, CarSim and SimReady are disabled in
   OptionalModules.ini, with Unity ON, as are the MDL/SimReady plugins in
   CarlaUE4.uproject and the SimReady dependency in CarlaTools.uplugin.
4. The CarlaUE4 target is built directly from the engine checkout:

   ```sh
   bash Engine/Build/BatchFiles/Linux/Build.sh CarlaUE4 Linux Shipping \
     -Project=/work/carla/Unreal/CarlaUE4/CarlaUE4.uproject -MaxParallelActions=8
   ```

The runtime uses the published image's cooked assets, with the executable and
the configuration files above replaced; no map recook is performed. Source
executables report 0.9.16 for client compatibility, so identify a build by its
hashes, never that version string alone.

## License

Licensed under either of [Apache License, Version 2.0](LICENSE-APACHE) or
[MIT license](LICENSE-MIT) at your option. The patches modify CARLA and its
Unreal Engine fork, neither of which is included.
