#!/usr/bin/env bash
# Compile the CARLA Shipping executable: the RPC idle wait and the GPU bridge
# camera. Runs inside the builder container that build.sh starts, with the
# durable workspace at /work and this repository at /src; see README.md.
# Every step is safe to re-run: the engine and CARLA scripts are incremental,
# and a stage whose inputs have not changed since it last finished is skipped.
set -euo pipefail

engine=/work/engine
carla=/work/carla
patches=/src/patches
project="$carla/Unreal/CarlaUE4"
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT

export UE4_ROOT="$engine"
export CARLA_BUILD_NO_COLOR=1

step() {
    echo "compile: $* ($(date -u +%FT%TZ))" >&2
}

# stage <checkout> <function> <input>...: run the function unless it last
# finished with the same body and inputs. The stamp lives in the checkout's
# .git, so replacing the checkout drops it with the outputs it vouches for.
# `rebuild` tells the function that other inputs left outputs behind; a stage
# that failed part way resumes instead.
stage() {
    local checkout="$1" run="$2" stamp key last="" rebuild=""
    shift 2
    stamp="$checkout/.git/moq-build/$run"
    key=$({ declare -f "$run"; printf '%s\n' "$@"; } | sha256sum | cut -d' ' -f1)
    [[ -e "$stamp" ]] && last=$(<"$stamp")
    if [[ -z "${FORCE_CARLA:-}" && "$last" == "$key" ]]; then
        step "$run is up to date"
        return
    fi
    if [[ -n "${FORCE_CARLA:-}" ]] || [[ -n "$last" && "$last" != "started $key" ]]; then
        rebuild=rebuilding
    fi
    step "running $run"
    mkdir -p "$(dirname "$stamp")"
    echo "${rebuild:-started} $key" >"$stamp"
    "$run"
    echo "$key" >"$stamp"
}

# The engine carries one patch: the timeline-semaphore feature the bridge
# camera's slots need. Nothing else may be compiled into it.
step "preparing engine sources"
bash /src/sources.sh "$engine" "$patches/engine-timeline-semaphore.patch"

engine_rev=$(git -C "$engine" rev-parse HEAD)
# The top-level Setup.sh passes --prompt, which combined with --force silently
# skips the fetch; call the fetcher directly. Epic's CDN no longer serves one of
# the license PDFs, which fails the whole fetch, and the build reads none.
engine_deps() {
    bash "$engine/Engine/Build/BatchFiles/Linux/GitDependencies.sh" --force \
        --exclude=Win32 --exclude=Win64 --exclude=Mac --exclude=Android \
        --exclude=IOS --exclude=TVOS --exclude=HoloLens \
        --exclude=/Engine/Source/ThirdParty/Licenses </dev/null
}
stage "$engine" engine_deps "$engine_rev"

# Installs the engine's v17 clang 10 SDK, which CARLA's Setup.sh compiles with.
engine_setup() {
    bash "$engine/Engine/Build/BatchFiles/Linux/Setup.sh" </dev/null
}
stage "$engine" engine_setup "$engine_rev"

step "preparing CARLA sources"
# The patches and the MoqBridge module are the only source changes to
# CARLA's code, and any other edit on a cached checkout is refused rather than
# compiled into this image. The module compiles against the bridge's C header,
# which rides along in it.
module="$scratch/module"
mkdir "$module"
cp -r /src/plugin/MoqBridge/. "$module/"
cp /src/include/carla_bridge.h "$module/Private/"
bash /src/sources.sh "$carla" \
    --scripted Util/BuildTools/Setup.sh \
    --scripted Unreal/CarlaUE4/CarlaUE4.uproject \
    --scripted Unreal/CarlaUE4/Plugins/CarlaTools/CarlaTools.uplugin \
    --overlay "$module" Unreal/CarlaUE4/Plugins/Carla/Source/MoqBridge \
    "$patches/rpc-idle-wait.patch" "$patches/bridge-camera.patch"

# Unreal Build Tool reparses every module when a project file is newer than its
# makefile, so the edits below touch a file only when its content changes.
put() {
    cmp -s "$1" "$2" || cp "$1" "$2"
}
# scripted <file> <function>: the function edits a copy of the commit's version.
scripted() {
    git -C "$carla" show "HEAD:$1" >"$scratch/edit"
    "$2" "$scratch/edit"
    put "$scratch/edit" "$carla/$1"
}
tools="$carla/Util/BuildTools"

# libpng 1.6.37 moved under SourceForge's older-releases directory. The
# ${LIBPNG_VERSION} is Setup.sh's own text, matched literally.
# shellcheck disable=SC2016
edit_setup() {
    sed -i 's#/files/libpng16/${LIBPNG_VERSION}/#/files/libpng16/older-releases/${LIBPNG_VERSION}/#' "$1"
    grep -Fq '/files/libpng16/older-releases/${LIBPNG_VERSION}/' "$1"
}
scripted Util/BuildTools/Setup.sh edit_setup

# The optional modules BuildCarlaUE4.sh would configure: Unity builds on, every
# module this image does not use off. It writes them on one line, which is what
# the Build.cs readers and the published image's file expect.
echo "Fast_dds ON Unity ON Ros2 OFF Pytorch OFF Chrono OFF CarSim OFF SimReady OFF" >"$scratch/modules"
put "$scratch/modules" "$project/Config/OptionalModules.ini"
edit_project() {
    python3 "$tools/enable_simready_to_uproject.py" -f="$1" -p=MDL
    python3 "$tools/enable_simready_to_uproject.py" -f="$1" -p=SimReady
    python3 "$tools/enable_carsim_to_uproject.py" -f="$1"
}
scripted Unreal/CarlaUE4/CarlaUE4.uproject edit_project
edit_plugin() {
    python3 "$tools/enable_simready_to_uproject.py" -f="$1" -p=SimReady
}
scripted Unreal/CarlaUE4/Plugins/CarlaTools/CarlaTools.uplugin edit_plugin

carla_rev=$(git -C "$carla" rev-parse HEAD)
carla_dependencies() {
    # Setup.sh and BuildOSM2ODR.sh keep any dependency already in Build, some
    # under a name without a version, so another commit's must go first. That
    # takes the later stages' outputs too, so their stamps go with them.
    if [[ -n "$rebuild" ]]; then
        rm -f "$carla/.git/moq-build/libcarla" "$carla/.git/moq-build/osm2odr_and_streetmap"
        rm -rf "$carla/Build" "$project/Plugins/Carla/CarlaDependencies" "$carla/PythonAPI/carla/dependencies"
    fi
    bash "$tools/Setup.sh" --python-version=3.10
    # Setup.sh generates the version the server reports to clients.
    grep -Fq "return \"${CARLA_RELEASE:?}\";" "$carla/LibCarla/source/carla/Version.h"
}
dependencies=("$carla_rev" "$engine_rev" "$CARLA_RELEASE" "$(sha256sum <"$tools/Setup.sh")")
stage "$carla" carla_dependencies "${dependencies[@]}"

libcarla() {
    # The server build installs the patched rpc/Server.h into the plugin's
    # CarlaDependencies, which is the copy Unreal compiles.
    bash "$tools/BuildLibCarla.sh" --server --release
    local installed="$project/Plugins/Carla/CarlaDependencies/include/carla/rpc/Server.h"
    if ! cmp "$carla/LibCarla/source/carla/rpc/Server.h" "$installed"; then
        echo "compile: $installed does not match the patched source" >&2
        exit 1
    fi
    grep -Fq make_work_guard "$installed"

    # The RPC suite lives in the client configuration, which builds against the
    # same header. The patch's regression fails without it.
    bash "$tools/BuildLibCarla.sh" --client --release
    "$carla/PythonAPI/carla/dependencies/test/libcarla_test_client_release" --gtest_filter='rpc.*'
}
stage "$carla" libcarla "${dependencies[@]}" "$(git -C "$carla" diff HEAD -- LibCarla | sha256sum)"

osm2odr_and_streetmap() {
    bash "$tools/BuildOSM2ODR.sh" --build
    bash "$tools/BuildUE4Plugins.sh" --build
}
stage "$carla" osm2odr_and_streetmap "${dependencies[@]}"

step "building CarlaUE4 Shipping"
(
    cd "$engine"
    bash Engine/Build/BatchFiles/Linux/Build.sh CarlaUE4 Linux Shipping \
        -Project="$project/CarlaUE4.uproject" -MaxParallelActions="${UE_JOBS:?}"
)

# Everything the runtime image overlays onto the published one.
out=/work/out
mkdir -p "$out"
# The .sym is the executable's crash-log symbol table: the published one would
# name the wrong functions.
cp "$project/Binaries/Linux/CarlaUE4-Linux-Shipping" \
    "$project/Binaries/Linux/CarlaUE4-Linux-Shipping.sym" "$out/"
# Carla.uplugin lists the MoqBridge module, which is what loads it before
# the RHI.
cp "$project/Config/OptionalModules.ini" "$project/CarlaUE4.uproject" \
    "$project/Plugins/CarlaTools/CarlaTools.uplugin" "$project/Plugins/Carla/Carla.uplugin" "$out/"
step "done: $(sha256sum "$out/CarlaUE4-Linux-Shipping")"
