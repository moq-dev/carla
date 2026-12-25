#!/usr/bin/env bash
# Print the build's limits for this host as "<memory> <ninja jobs> <unreal
# jobs>", for build.sh. BUILD_MEMORY, NINJA_JOBS and UE_JOBS override each one.
#
# The ceilings are what the build has always used: 36 GiB for 12 ninja or 10
# Unreal compilers. A smaller host runs fewer of them, keeping that much memory
# for each, and a quarter of its RAM stays outside the build's cap.
set -euo pipefail

meminfo="${1:-/proc/meminfo}"

min() {
    local least="$1" value
    for value in "$@"; do
        if ((value < least)); then least="$value"; fi
    done
    echo "$least"
}

if [[ -n "${BUILD_MEMORY:-}" ]]; then
    memory="$BUILD_MEMORY"
    # podman's units (b, k, m, g, optionally as kb or kib) in numfmt's spelling.
    units="${memory^^}"
    units="${units%B}"
    if ! bytes="$(numfmt --from=iec "${units%I}" 2>/dev/null)"; then
        echo "limits: BUILD_MEMORY=$memory is not a size such as 24g" >&2
        exit 1
    fi
    mib=$((bytes / 1024 / 1024))
else
    kib="$(sed -nE 's/^MemTotal:[[:space:]]+([0-9]+) kB$/\1/p' "$meminfo")"
    if [[ -z "$kib" ]]; then
        echo "limits: no MemTotal in $meminfo; set BUILD_MEMORY" >&2
        exit 1
    fi
    mib="$(min $((36 * 1024)) $((kib * 3 / 4 / 1024)))"
    memory="${mib}m"
fi

cores="$(nproc)"
# At least one job, however small the host.
ninja_jobs="$(min 12 "$cores" $((mib * 12 / (36 * 1024) + (mib < 3 * 1024))))"
ue_jobs="$(min 10 "$cores" $((mib * 10 / (36 * 1024) + (mib * 10 < 36 * 1024))))"

echo "$memory ${NINJA_JOBS:-$ninja_jobs} ${UE_JOBS:-$ue_jobs}"
