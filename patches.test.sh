#!/usr/bin/env bash
# Offline test for patches/: each patch parses in full and changes something.
# Whether it applies needs the pinned sources, which compile.sh checks.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")"

shopt -s nullglob
patches=(patches/*.patch)
if ((${#patches[@]} == 0)); then
    echo "patches.test: no patches in patches/" >&2
    exit 1
fi
for patch in "${patches[@]}"; do
    # git apply takes an empty file for a patch that does nothing.
    if [[ ! -s "$patch" ]] || ! git apply --stat "$patch" || [[ -z "$(git apply --numstat "$patch")" ]]; then
        echo "patches.test: $patch is empty or not a valid patch" >&2
        exit 1
    fi
done

echo "patches.test.sh: ok"
