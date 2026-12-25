#!/usr/bin/env bash
# Build the CARLA simulator image moq's CARLA demo needs from source: clean
# CARLA plus rpc-idle-wait.patch and the GPU bridge camera, on the engine plus
# its timeline-semaphore patch, compiled in a rootless Ubuntu 22.04 container,
# with moq's bridge library beside it, overlaid onto the published image. Prints
# the local tag to pin as CARLA_IMAGE.
#
#   build.sh [--force-carla | --bridge-only] <moq checkout>
#
# CARLA is compiled only when one of its inputs changed since the last build in
# this workspace, so a change to the bridge library alone skips it.
# --force-carla: compile it regardless, its dependencies from scratch.
# --bridge-only: fail, before building anything, if it needs compiling.
#
# Needs the Epic-gated CarlaUnreal/UnrealEngine repo through `gh`, and about
# 60 GB with podman's images; preflight.sh checks both. Re-running resumes:
# sources, the engine's dependency fetch, and every compiled step are kept in
# the workspace, which is deliberately not /tmp.
set -euo pipefail

usage="usage: build.sh [--force-carla | --bridge-only] <moq checkout>"
mode=auto
force_carla=
case "${1:-}" in
    --force-carla) mode=force force_carla=1 ;;
    --bridge-only) mode=bridge ;;
esac
[[ "$mode" == auto ]] || shift
if (($# != 1)) || [[ "$1" == -* ]]; then
    echo "$usage" >&2
    exit 1
fi

# This repository, mounted read-only into the CARLA build: compile.sh reads the
# patches, the plugin, and its header from it.
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# A moq checkout, mounted read-only into the bridge build: the bridge crate
# (demo/carla/bridge) is a Cargo workspace of its own inside it.
moq="$(cd "$1" && pwd)"

# The plugin compiles against this repository's copy of the bridge's C header,
# and the library implements moq's. They must be the same file.
if ! cmp -s "$here/include/carla_bridge.h" "$moq/demo/carla/bridge/include/carla_bridge.h"; then
    echo "build: include/carla_bridge.h differs from $moq/demo/carla/bridge/include/carla_bridge.h;" \
        "change both together" >&2
    exit 1
fi
work="${CARLA_BUILD:-$HOME/.cache/moq-carla-build}"

carla_rev=294096eb1c38eabf246e4f3a9cdab704e33a7f4c
carla_release=0.9.16
engine_url=https://github.com/CarlaUnreal/UnrealEngine.git
engine_rev=e9d9e60c85f643e10eeb03f42f61554d18dcb30f
builder=localhost/moq-carla-builder:22.04
# The bridge library runs inside the published image, Ubuntu 20.04 with glibc
# 2.31, so it is built on Debian bullseye, which has the same glibc, with the
# image's own toolchain rather than moq's patch-level pin. The slim image is
# enough: the bridge's workspace compiles no C or C++, and it links with gcc.
rust=docker.io/library/rust:1.98.0-slim-bullseye@sha256:1e4acf0228e68cd94b5ab7a5e0b1ab48963ed55117d0f3b785fc117ee32adef8

# The build may share its host with a running simulator. It runs at idle CPU and
# I/O priority, and the memory cap makes an out-of-memory kill land in the build.
limits="$(bash "$here/limits.sh")"
read -r memory ninja_jobs ue_jobs <<<"$limits"

mkdir -p "$work/logs" "$work/home" "$work/bridge" "$work/out" "$work/stamps"
# The containers, named after the workspace, replace any an interrupted run left
# behind, so a second build of it must not start beside a live one. They do not
# inherit the lock.
container="moq-carla-build-$(sha256sum <<<"$work" | cut -c1-12)"
exec 9>"$work/lock"
if ! flock -n 9; then
    echo "build: another build is using $work" >&2
    exit 1
fi

# Everything the CARLA build reads, and what it leaves in out/ for the image.
carla_inputs="$({
    echo "$carla_rev $carla_release $engine_rev"
    cd "$here"
    find builder.Containerfile compile.sh sources.sh include/carla_bridge.h patches plugin/MoqBridge \
        -type f -print0 | LC_ALL=C sort -z | xargs -0 sha256sum
} | sha256sum | cut -d' ' -f1)"
carla_stamp="$work/stamps/carla-shipping.sha256"
carla_state() {
    echo "inputs $carla_inputs"
    (cd "$work/out" && sha256sum CarlaUE4-Linux-Shipping CarlaUE4-Linux-Shipping.sym \
        OptionalModules.ini CarlaUE4.uproject CarlaTools.uplugin Carla.uplugin)
}
compile_carla=1
if [[ "$mode" != force && -e "$carla_stamp" ]] && carla_state 2>/dev/null | cmp -s - "$carla_stamp"; then
    compile_carla=
elif [[ "$mode" == bridge ]]; then
    echo "build: --bridge-only, but CARLA's inputs changed since the last build in $work, or it has none" >&2
    exit 1
fi
bash "$here/preflight.sh" "$work" "$engine_url"
echo "build: $memory of memory, $ninja_jobs ninja jobs, $ue_jobs Unreal jobs" >&2

log="$work/logs/compile-$(date -u +%Y%m%dT%H%M%SZ).log"
echo "build: compiling the bridge library, log in $log" >&2
podman run --rm --replace --name "$container-bridge" \
    --userns=keep-id --security-opt label=disable --memory="$memory" \
    -e CARGO_HOME=/work/bridge/cargo -e CARGO_TARGET_DIR=/work/bridge/target \
    -e RUSTUP_TOOLCHAIN=1.98.0 -e CARGO_BUILD_JOBS="$ninja_jobs" \
    -v "$work:/work" -v "$moq:/moq:ro" -w /moq \
    "$rust" nice -n 19 ionice -c3 cargo build --locked --release --manifest-path demo/carla/bridge/Cargo.toml 9>&- 2>&1 | tee "$log" >&2
cp "$work/bridge/target/release/libcarla_bridge.so" "$work/out/"

if [[ -z "$compile_carla" ]]; then
    echo "build: CARLA is unchanged, reusing $work/out" >&2
else
    bash "$here/checkout.sh" "$work/carla" https://github.com/carla-simulator/carla.git "$carla_rev"
    # CARLA names its version after a `ue4/<release>` branch and otherwise after the
    # short hash, which clients refuse as a version mismatch. Local edits survive.
    git -C "$work/carla" checkout -q -B "ue4/$carla_release"
    # Epic-gated: GitHub serves it only to accounts linked to an Epic account.
    bash "$here/checkout.sh" "$work/engine" "$engine_url" "$engine_rev" \
        -c credential.helper= -c 'credential.helper=!gh auth git-credential'

    podman build -q -t "$builder" -f "$here/builder.Containerfile" "$here" >/dev/null

    echo "build: compiling CARLA, log in $log" >&2
    # label=disable: relabeling the workspace for SELinux would walk tens of GB.
    podman run --rm --replace --name "$container" \
        --userns=keep-id --security-opt label=disable --memory="$memory" \
        -e HOME=/work/home -e CARLA_RELEASE="$carla_release" \
        -e FORCE_CARLA="$force_carla" -e NINJA_JOBS="$ninja_jobs" -e UE_JOBS="$ue_jobs" \
        -v "$work:/work" -v "$here:/src:ro" \
        "$builder" nice -n 19 ionice -c3 bash /src/compile.sh 9>&- 2>&1 | tee -a "$log" >&2
    carla_state >"$carla_stamp"
fi

sha="$(sha256sum "$work/out/CarlaUE4-Linux-Shipping" | cut -d' ' -f1)"
bridge_sha="$(sha256sum "$work/out/libcarla_bridge.so" | cut -d' ' -f1)"
tag="localhost/moq-carla:$carla_release-bridge-${sha:0:12}-${bridge_sha:0:12}"
podman build -q -t "$tag" --label "moq.carla.shipping-sha256=$sha" \
    --label "moq.carla.bridge-sha256=$bridge_sha" \
    -f "$here/runtime.Containerfile" "$work/out" >/dev/null
echo "build: $tag (CarlaUE4-Linux-Shipping sha256 $sha, libcarla_bridge.so sha256 $bridge_sha)" >&2
echo "$tag"
