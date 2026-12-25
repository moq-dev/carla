#!/usr/bin/env bash
# Put a checkout (CARLA or the engine) into the build's source state: its
# pinned commit plus the given patches, overlays and scripted edits, and
# nothing else. A cached checkout can carry other edits at the same commit
# (an experiment, a hand edit), and those would ship inside an
# image labelled as this build, so they are refused rather than compiled.
#
#   sources.sh <checkout> [--scripted <file>]... [--overlay <dir> <dest>]... <patch>...
#   sources.sh <checkout> --reset
#
# --scripted: a file the build rewrites itself later, from the commit's version.
# --overlay:  a directory of this repository kept identical at <dest>, which the
#             checkout does not track.
# --reset:    put back every tracked file an earlier run changed, for
#             checkout.sh to move the checkout to another commit.
#
# What a run changed is recorded inside the checkout's .git, so a later one can
# tell an outdated patch, which it replaces, from a hand edit, which it refuses.
# Files that already hold the right content keep their timestamps, so Unreal
# does not rebuild them.
set -euo pipefail

usage="usage: sources.sh <checkout> (--reset | [--scripted <file>]... [--overlay <dir> <dest>]... <patch>...)"
checkout="${1:?$usage}"
shift
reset=
scripted=()
overlay_dirs=()
overlay_dests=()
patches=()
while (($#)); do
    case "$1" in
        --reset)
            reset=1
            shift
            ;;
        --scripted)
            scripted+=("${2:?$usage}")
            shift 2
            ;;
        --overlay)
            overlay_dirs+=("$(cd "${2:?$usage}" && pwd)")
            overlay_dests+=("${3:?$usage}")
            shift 3
            ;;
        *)
            patches+=("$(cd "$(dirname "$1")" && pwd)/$(basename "$1")")
            shift
            ;;
    esac
done
if [[ -n "$reset" ]]; then
    ((${#patches[@]} + ${#scripted[@]} + ${#overlay_dirs[@]} == 0)) || { echo "$usage" >&2; exit 1; }
elif ((${#patches[@]} == 0)); then
    echo "$usage" >&2
    exit 1
fi

# One line per thing the build owns: `scripted <file>`, `overlay <dest>`, or
# `patched <sha256> <file>` with the content the patches gave it.
record="$(git -C "$checkout" rev-parse --absolute-git-dir)/moq-build/sources"
mkdir -p "$(dirname "$record")"
[[ -e "$record" ]] || : >"$record"
if [[ -n "$reset" ]]; then
    mapfile -t overlay_dests < <(sed -n 's/^overlay //p' "$record")
fi

content() {
    sha256sum <"$1" | cut -d' ' -f1
}

# The patched files must be exactly the commit plus the patches, so build them
# from the commit. In its own repository, so `git apply` works relative to it
# even when the temporary directory sits inside another checkout.
expected=$(mktemp -d)
trap 'rm -rf "$expected"' EXIT
git init -q "$expected"
patched=()
for patch in "${patches[@]}"; do
    mapfile -t files < <(git -C "$checkout" apply --numstat "$patch" | cut -f3)
    if ((${#files[@]} == 0)); then
        echo "sources: $patch changes no file" >&2
        exit 1
    fi
    for file in "${files[@]}"; do
        # An earlier patch may have changed it already.
        [[ -e "$expected/$file" ]] && continue
        mkdir -p "$expected/$(dirname "$file")"
        git -C "$checkout" show "HEAD:$file" >"$expected/$file"
        patched+=("$file")
    done
    (cd "$expected" && git apply "$patch")
done
wanted=$(
    for file in "${scripted[@]}"; do echo "scripted $file"; done
    for dest in "${overlay_dests[@]}"; do echo "overlay $dest"; done
    for file in "${patched[@]}"; do echo "patched $(content "$expected/$file") $file"; done
)

# Sort every edit into what this run wants already, what an earlier run left
# behind, and what the build never made.
stale=()
unexpected=()
while IFS= read -r file; do
    sum=missing
    [[ -f "$checkout/$file" ]] && sum=$(content "$checkout/$file")
    if grep -qxF -e "scripted $file" -e "patched $sum $file" <<<"$wanted"; then
        continue
    elif grep -qxF -e "scripted $file" -e "patched $sum $file" "$record"; then
        stale+=("$file")
    else
        unexpected+=("$file")
    fi
done < <(git -C "$checkout" -c core.quotePath=false diff --name-only HEAD)

# Unreal Build Tool compiles every source file under a module, tracked or not,
# so untracked sources count as edits too, except inside an overlay.
under_overlay() {
    local dest
    for dest in "${overlay_dests[@]}"; do
        [[ "$1" == "$dest"/* ]] && return 0
    done
    return 1
}
while IFS= read -r file; do
    under_overlay "$file" || unexpected+=("$file")
done < <(git -C "$checkout" -c core.quotePath=false ls-files --others --exclude-standard |
    grep -E '\.(c|cc|cpp|cxx|h|hh|hpp|hxx|inl|ipp|cs)$')
if ((${#unexpected[@]})); then
    printf 'sources: %s has edits this build does not make:\n' "$checkout" >&2
    printf '%s\n' "${unexpected[@]}" >&2
    exit 1
fi

# Recorded before anything changes, so an interrupted run's edits are known too.
[[ -n "$reset" ]] || printf '%s\n' "$wanted" >>"$record"
if ((${#stale[@]})); then
    git -C "$checkout" checkout -q HEAD -- "${stale[@]}"
fi
# The overlays stay in place, and recorded: only a run given them syncs them.
[[ -z "$reset" ]] || exit 0
for file in "${patched[@]}"; do
    cmp -s "$expected/$file" "$checkout/$file" || cp "$expected/$file" "$checkout/$file"
done

# Overlays are synced by content, so an unchanged file keeps its timestamp and
# Unreal does not rebuild it.
for index in "${!overlay_dirs[@]}"; do
    dir="${overlay_dirs[$index]}"
    dest="$checkout/${overlay_dests[$index]}"
    if git -C "$checkout" ls-files --error-unmatch "${overlay_dests[$index]}" >/dev/null 2>&1; then
        echo "sources: overlay destination ${overlay_dests[$index]} is tracked by $checkout" >&2
        exit 1
    fi
    mkdir -p "$dest"
    while IFS= read -r -d '' file; do
        mkdir -p "$dest/$(dirname "$file")"
        cmp -s "$dir/$file" "$dest/$file" || cp "$dir/$file" "$dest/$file"
    done < <(cd "$dir" && find . -type f -print0)
    while IFS= read -r -d '' file; do
        [[ -e "$dir/$file" ]] || rm "$dest/$file"
    done < <(cd "$dest" && find . -type f -print0)
done

printf '%s\n' "$wanted" >"$record"
