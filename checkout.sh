#!/usr/bin/env bash
# A shallow checkout of exactly one commit, for build.sh. A checkout already at
# that commit is left alone so a re-run keeps its build outputs, and one at
# another commit moves in place, keeping them too, unless it holds edits the
# build did not make. A first fetch lands in a staging directory renamed into
# place only once it succeeds, so a failed fetch (no Epic authorization, a
# dropped connection) leaves nothing that blocks the next attempt.
set -euo pipefail

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

dir="${1:?usage: checkout.sh <dir> <url> <rev> [git-config-args...]}"
url="${2:?usage: checkout.sh <dir> <url> <rev> [git-config-args...]}"
rev="${3:?usage: checkout.sh <dir> <url> <rev> [git-config-args...]}"
shift 3

# The commit this script last left the checkout at, so a local one is not lost.
built=refs/moq-build/commit
if [[ "$(git -C "$dir" rev-parse HEAD 2>/dev/null)" == "$rev" ]]; then
    git -C "$dir" update-ref "$built" "$rev"
    exit 0
fi
if [[ -e "$dir" ]]; then
    # Its own repository, not one it happens to sit inside.
    if [[ ! -e "$dir/.git" ]]; then
        echo "checkout: $dir exists but is not a checkout; move it aside" >&2
        exit 1
    fi
    if [[ "$(git -C "$dir" rev-parse HEAD)" != "$(git -C "$dir" rev-parse -q --verify "$built")" ]]; then
        echo "checkout: $dir is at a commit the build did not check out; move it aside" >&2
        exit 1
    fi
    if ! bash "$here/sources.sh" "$dir" --reset; then
        echo "checkout: cannot move $dir to $rev; undo those edits or move it aside" >&2
        exit 1
    fi
    git -C "$dir" "$@" fetch --depth 1 "$url" "$rev"
    git -C "$dir" checkout -q --detach FETCH_HEAD
    git -C "$dir" update-ref "$built" "$rev"
    exit 0
fi
staging="$dir.partial"
rm -rf "$staging"
git init -q "$staging"
git -C "$staging" "$@" fetch --depth 1 "$url" "$rev"
git -C "$staging" checkout -q --detach FETCH_HEAD
git -C "$staging" update-ref "$built" "$rev"
mv "$staging" "$dir"
