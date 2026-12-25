#!/usr/bin/env bash
# Refuse a host that cannot finish the build, before build.sh fetches or
# compiles anything: a missing tool, no access to the Epic-gated engine, or too
# little disk for what is not there yet.
set -euo pipefail

work="${1:?usage: preflight.sh <workspace> <engine url>}"
engine_url="${2:?usage: preflight.sh <workspace> <engine url>}"

missing=()
for tool in git git-lfs gh podman; do
    command -v "$tool" >/dev/null || missing+=("$tool")
done
if ((${#missing[@]})); then
    echo "preflight: not installed: ${missing[*]}" >&2
    exit 1
fi

# The same credentials checkout.sh fetches with. git's own error stays visible,
# since a dropped connection fails here too.
if [[ ! -e "$work/engine" ]] && ! GIT_TERMINAL_PROMPT=0 git -c credential.helper= \
    -c 'credential.helper=!gh auth git-credential' ls-remote "$engine_url" HEAD >/dev/null; then
    cat >&2 <<-MESSAGE
	preflight: cannot read $engine_url (git's error is above).
	GitHub serves it only to accounts linked to an Epic Games account:
	  1. Sign in as that GitHub account: gh auth login
	  2. Connect it at https://www.epicgames.com/account/connections
	  3. Accept the emailed invitation: https://github.com/orgs/EpicGames/invitation
	MESSAGE
    exit 1
fi

# About 60 GB in all: 40 of sources and build outputs in the workspace, and 20
# of images in podman's storage, nearly all of it the published CARLA image.
# Only what is still missing has to fit, so a resumed build is not refused.
work_gb=40
if [[ -e "$work/out/CarlaUE4-Linux-Shipping" ]]; then
    work_gb=0
else
    used="$(du -s --block-size=1GB "$work" | cut -f1)"
    work_gb=$((used < work_gb ? work_gb - used : 0))
fi
images_gb=20
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
base="$(sed -n 's/^FROM //p' "$here/runtime.Containerfile")"
if podman image exists "$base"; then
    images_gb=0
fi
storage="$(podman info --format '{{.Store.GraphRoot}}')"

# <directory>: its filesystem and the GB free there.
free() {
    df --output=source,avail --block-size=1GB "$1" | tail -n 1
}
# <directory> <GB needed> <GB free>
need() {
    if (($3 < $2)); then
        echo "preflight: $1 has $3 GB free and the build needs about $2 GB more there;" \
            "free some space, or move the workspace with CARLA_BUILD" >&2
        exit 1
    fi
}
work_free="$(free "$work")"
storage_free="$(free "$storage")"
read -r work_fs work_free <<<"$work_free"
read -r storage_fs storage_free <<<"$storage_free"
if [[ "$work_fs" == "$storage_fs" ]]; then
    need "$work (with podman's $storage)" $((work_gb + images_gb)) "$work_free"
else
    need "$work" "$work_gb" "$work_free"
    need "$storage" "$images_gb" "$storage_free"
fi
