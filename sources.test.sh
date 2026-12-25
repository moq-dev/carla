#!/usr/bin/env bash
# Offline test for sources.sh and checkout.sh against throwaway git repos: a
# cached checkout with edits the build does not make is refused, the patches
# apply once, re-run cleanly and can be updated in place, an overlay is kept
# identical, a cached checkout moves to a new commit, and a failed fetch leaves
# nothing behind that blocks the next attempt.
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# A hook in a linked worktree exports GIT_DIR, which would point every git call
# below at the real repository instead of the throwaway ones.
while read -r variable; do
    unset "$variable"
done < <(git rev-parse --local-env-vars)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
export GIT_AUTHOR_NAME=t GIT_AUTHOR_EMAIL=t@t GIT_COMMITTER_NAME=t GIT_COMMITTER_EMAIL=t@t

fail() {
    echo "sources.test: $*" >&2
    exit 1
}

# A miniature CARLA tree holding the files the patch and the build touch.
repo="$tmp/carla"
git init -q "$repo"
mkdir -p "$repo/LibCarla/source/carla/rpc" "$repo/LibCarla/source/test/client" \
    "$repo/Util/BuildTools" "$repo/Unreal/CarlaUE4/Plugins/CarlaTools" "$repo/Unreal/CarlaUE4/Source"
printf 'void SyncRunFor() {\n  run_for();\n}\n' >"$repo/LibCarla/source/carla/rpc/Server.h"
printf 'TEST(rpc, a) {}\n' >"$repo/LibCarla/source/test/client/test_rpc.cpp"
printf 'url=old\n' >"$repo/Util/BuildTools/Setup.sh"
printf '{}\n' >"$repo/Unreal/CarlaUE4/CarlaUE4.uproject"
printf '{}\n' >"$repo/Unreal/CarlaUE4/Plugins/CarlaTools/CarlaTools.uplugin"
printf 'sensor\n' >"$repo/Unreal/CarlaUE4/Source/Sensor.cpp"
git -C "$repo" add -A
git -C "$repo" commit -qm base
rev=$(git -C "$repo" rev-parse HEAD)

# The patches under test: one touches the RPC files, the other the sensor.
work="$tmp/work"
git clone -q "$repo" "$work"
printf 'void SyncRunFor() {\n  guard();\n  run_for();\n}\n' >"$work/LibCarla/source/carla/rpc/Server.h"
printf 'TEST(rpc, a) {}\nTEST(rpc, idle) {}\n' >"$work/LibCarla/source/test/client/test_rpc.cpp"
patch="$tmp/rpc.patch"
git -C "$work" diff >"$patch"
git -C "$work" checkout -q -- .
printf 'sensor\nbridge\n' >"$work/Unreal/CarlaUE4/Source/Sensor.cpp"
camera="$tmp/camera.patch"
git -C "$work" diff >"$camera"
rm -rf "$work"

# The plugin module the build copies into the checkout.
plugin="$tmp/plugin"
mkdir -p "$plugin/Private"
printf 'module\n' >"$plugin/Plugin.Build.cs"
printf 'camera\n' >"$plugin/Private/Camera.cpp"
dest=Unreal/CarlaUE4/Plugins/MoqBridge

fresh() {
    rm -rf "$tmp/co"
    git clone -q "$repo" "$tmp/co"
}

sources() {
    bash "$here/sources.sh" "$tmp/co" --scripted Util/BuildTools/Setup.sh \
        --scripted Unreal/CarlaUE4/CarlaUE4.uproject \
        --scripted Unreal/CarlaUE4/Plugins/CarlaTools/CarlaTools.uplugin \
        --overlay "$plugin" "$dest" "$@"
}

# Pristine: the patches apply, and a re-run with the scripted edits in place passes.
# Run from a subdirectory of another repository, where a bare `git apply`
# silently skips every path outside that subdirectory.
fresh
(cd "$repo/Util" && sources "$patch" "$camera")
grep -q guard "$tmp/co/LibCarla/source/carla/rpc/Server.h" || fail "patch was not applied"
grep -q bridge "$tmp/co/Unreal/CarlaUE4/Source/Sensor.cpp" || fail "second patch was not applied"
cmp -s "$plugin/Private/Camera.cpp" "$tmp/co/$dest/Private/Camera.cpp" || fail "overlay was not copied"
printf 'url=new\n' >"$tmp/co/Util/BuildTools/Setup.sh"
kept=("$dest/Plugin.Build.cs" Util/BuildTools/Setup.sh Unreal/CarlaUE4/Source/Sensor.cpp)
(cd "$tmp/co" && touch -d 2000-01-01 "${kept[@]}")
sources "$patch" "$camera"
grep -qx 'url=new' "$tmp/co/Util/BuildTools/Setup.sh" || fail "scripted edit was lost"
# Unchanged files keep their timestamps, so Unreal does not rebuild them.
for file in "${kept[@]}"; do
    [[ "$(stat -c %Y "$tmp/co/$file")" == "$(date -d 2000-01-01 +%s)" ]] || fail "unchanged $file was rewritten"
done

# The overlay follows its source: a changed file is copied, a removed one goes.
printf 'camera v2\n' >"$plugin/Private/Camera.cpp"
printf 'stale\n' >"$tmp/co/$dest/Private/Stale.cpp"
sources "$patch" "$camera"
grep -qx 'camera v2' "$tmp/co/$dest/Private/Camera.cpp" || fail "a changed overlay file was not copied"
[[ ! -e "$tmp/co/$dest/Private/Stale.cpp" ]] || fail "a file gone from the overlay was kept"

# A checkout cached by a build with fewer patches takes the new one.
fresh
sources "$patch"
sources "$patch" "$camera"
grep -q bridge "$tmp/co/Unreal/CarlaUE4/Source/Sensor.cpp" || fail "a new patch was not applied to a cached checkout"

# An updated patch replaces the version an earlier run applied, and only that.
updated="$tmp/updated.patch"
sed 's/^+bridge$/+bridge v2/' "$camera" >"$updated"
sources "$patch" "$updated"
printf 'sensor\nbridge v2\n' | cmp -s - "$tmp/co/Unreal/CarlaUE4/Source/Sensor.cpp" ||
    fail "an updated patch did not replace the old one"
grep -q guard "$tmp/co/LibCarla/source/carla/rpc/Server.h" || fail "updating one patch lost another"

# A hand edit on top of an outdated patch is still refused, and kept.
printf 'by hand\n' >>"$tmp/co/Unreal/CarlaUE4/Source/Sensor.cpp"
if sources "$patch" "$camera" 2>"$tmp/err"; then
    fail "replaced a patched file with extra edits"
fi
grep -q Sensor.cpp "$tmp/err" || fail "refusal did not name the edited file"
grep -qx 'by hand' "$tmp/co/Unreal/CarlaUE4/Source/Sensor.cpp" || fail "a refused edit was discarded"

# A dropped patch goes, but only one an earlier run recorded applying.
fresh
sources "$patch" "$camera"
sources "$patch"
grep -q bridge "$tmp/co/Unreal/CarlaUE4/Source/Sensor.cpp" && fail "a dropped patch was kept"
sources "$patch" "$camera"
rm -r "$tmp/co/.git/moq-build"
if sources "$patch" 2>"$tmp/err"; then
    fail "accepted a patch it was not given"
fi
grep -q Sensor.cpp "$tmp/err" || fail "refusal did not name the patched file"

# An edit outside what the build makes (an experiment left in a cached checkout) is refused.
fresh
printf 'readback\n' >>"$tmp/co/Unreal/CarlaUE4/Source/Sensor.cpp"
if sources "$patch" 2>"$tmp/err"; then
    fail "accepted an unrelated source edit"
fi
grep -q Sensor.cpp "$tmp/err" || fail "refusal did not name the edited file"

# So is an untracked source file, which Unreal would compile all the same.
fresh
printf 'readback\n' >"$tmp/co/Unreal/CarlaUE4/Source/Readback.cpp"
if sources "$patch" "$camera" 2>"$tmp/err"; then
    fail "accepted an untracked source file"
fi
grep -q Readback.cpp "$tmp/err" || fail "refusal did not name the untracked file"

# A patched file carrying more than the patch is refused too.
fresh
sources "$patch" "$camera"
printf '// extra\n' >>"$tmp/co/LibCarla/source/carla/rpc/Server.h"
if sources "$patch" "$camera" 2>/dev/null; then
    fail "accepted a patched file with extra edits"
fi

# A failed fetch leaves nothing behind, so the next attempt succeeds.
if bash "$here/checkout.sh" "$tmp/fetched" "file://$tmp/missing" "$rev" 2>/dev/null; then
    fail "fetch from a missing repository succeeded"
fi
[[ ! -e "$tmp/fetched" ]] || fail "a failed fetch left $tmp/fetched behind"
bash "$here/checkout.sh" "$tmp/fetched" "file://$repo" "$rev"
[[ "$(git -C "$tmp/fetched" rev-parse HEAD)" == "$rev" ]] || fail "retry did not check out $rev"
# Already at the commit: left alone.
bash "$here/checkout.sh" "$tmp/fetched" "file://$tmp/missing" "$rev"

# A new commit moves a cached checkout in place: the build's own edits are
# reset and applied again, its overlay and outputs stay.
printf 'sensor v2\n' >"$repo/Unreal/CarlaUE4/Source/Sensor.cpp"
printf 'url=v2\n' >"$repo/Util/BuildTools/Setup.sh"
git -C "$repo" commit -qam bump
bump=$(git -C "$repo" rev-parse HEAD)
printf -- '--- a/%s\n+++ b/%s\n@@ -1 +1,2 @@\n sensor v2\n+bridge\n' \
    Unreal/CarlaUE4/Source/Sensor.cpp{,} >"$camera.bump"
rm -rf "$tmp/co"
mv "$tmp/fetched" "$tmp/co"
sources "$patch" "$camera"
printf 'url=new\n' >"$tmp/co/Util/BuildTools/Setup.sh"
printf 'object\n' >"$tmp/co/output.o"

# Not over an edit the build did not make, tracked or untracked.
move() {
    bash "$here/checkout.sh" "$tmp/co" "$1" "$bump" 2>"$tmp/err"
}
server="$tmp/co/LibCarla/source/carla/rpc/Server.h"
cp "$server" "$tmp/server"
printf '// by hand\n' >>"$server"
move "file://$repo" && fail "moved a checkout with a hand edit"
grep -q Server.h "$tmp/err" || fail "refusal did not name the edited file"
grep -qx '// by hand' "$server" || fail "a refused move discarded a hand edit"
cp "$tmp/server" "$server"
printf 'stray\n' >"$tmp/co/Unreal/CarlaUE4/Source/Stray.cpp"
move "file://$repo" && fail "moved a checkout with an untracked source file"
grep -q Stray.cpp "$tmp/err" || fail "refusal did not name the untracked file"
rm "$tmp/co/Unreal/CarlaUE4/Source/Stray.cpp"

# Nor over a local commit, which only the checkout holds.
git -C "$tmp/co" commit -qam local
move "file://$repo" && fail "moved a checkout off a local commit"
git -C "$tmp/co" reset -q --mixed "$rev"

# A failed fetch does not block the next attempt here either.
move "file://$tmp/missing" && fail "moved to a commit it could not fetch"
move "file://$repo" || fail "did not move a checkout holding only the build's edits: $(<"$tmp/err")"
[[ "$(git -C "$tmp/co" rev-parse HEAD)" == "$bump" ]] || fail "the move did not check out $bump"
grep -qx 'url=v2' "$tmp/co/Util/BuildTools/Setup.sh" || fail "a scripted edit outlived the move"
[[ -e "$tmp/co/output.o" && -e "$tmp/co/$dest/Plugin.Build.cs" ]] || fail "the move dropped build outputs"
sources "$patch" "$camera.bump"
printf 'sensor v2\nbridge\n' | cmp -s - "$tmp/co/Unreal/CarlaUE4/Source/Sensor.cpp" ||
    fail "the patch was not applied after the move"

# A directory inside some other repository is not a checkout to move.
mkdir "$repo/nested"
if bash "$here/checkout.sh" "$repo/nested" "file://$repo" "$rev" 2>/dev/null; then
    fail "moved the repository around a plain directory"
fi
[[ "$(git -C "$repo" rev-parse HEAD)" == "$bump" ]] || fail "a plain directory moved its enclosing repository"

echo "sources.test.sh: ok"
