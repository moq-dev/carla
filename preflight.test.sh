#!/usr/bin/env bash
# Offline test for limits.sh and preflight.sh, with fixture memory sizes and
# stubs for the host's tools: small hosts get fewer jobs, overrides win, and a
# host that cannot finish the build is refused with the reason.
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
unset BUILD_MEMORY NINJA_JOBS UE_JOBS

fail() {
    echo "preflight.test: $*" >&2
    exit 1
}

# <name> <script body>: a stub ahead of the real tool on PATH.
stubs="$tmp/bin"
mkdir "$stubs"
stub() {
    printf '#!/bin/sh\n%s\n' "$2" >"$stubs/$1"
    chmod +x "$stubs/$1"
}

# <expected> <MemTotal in kB> <cores> [VAR=value...]
limits() {
    local expected="$1" got
    printf 'MemTotal:       %s kB\nMemFree:        1 kB\n' "$2" >"$tmp/meminfo"
    stub nproc "echo $3"
    shift 3
    got="$(env PATH="$stubs:$PATH" "$@" "$BASH" "$here/limits.sh" "$tmp/meminfo")"
    [[ "$got" == "$expected" ]] || fail "limits printed '$got', not '$expected'"
}

# MemTotal is what the kernel leaves of 16, 32, 64 and 128 GB.
limits "11718m 3 3" 16000000 16
limits "23437m 7 6" 32000000 16
limits "36864m 12 10" 65000000 32
limits "36864m 12 10" 131000000 64
# Cores bound the jobs when memory does not, and a tiny host still gets one.
limits "36864m 4 4" 65000000 4
limits "1464m 1 1" 2000000 2
# Each override wins, and jobs follow an overridden memory limit.
limits "36864m 20 10" 65000000 32 NINJA_JOBS=20
limits "36864m 12 24" 65000000 32 UE_JOBS=24
limits "12g 4 3" 65000000 32 BUILD_MEMORY=12g
limits "12288MiB 4 3" 65000000 32 BUILD_MEMORY=12288MiB
if BUILD_MEMORY=lots "$BASH" "$here/limits.sh" "$tmp/meminfo" 2>"$tmp/err"; then
    fail "accepted BUILD_MEMORY=lots"
fi
grep -q 'BUILD_MEMORY=lots' "$tmp/err" || fail "refusal did not name BUILD_MEMORY"
printf 'MemFree: 1 kB\n' >"$tmp/meminfo"
if "$BASH" "$here/limits.sh" "$tmp/meminfo" 2>/dev/null; then
    fail "accepted a meminfo without MemTotal"
fi

work="$tmp/work"
url=https://example.invalid/engine.git
preflight() {
    PATH="$stubs:$PATH" "$BASH" "$here/preflight.sh" "$work" "$url" 2>"$tmp/err"
}
# <text>: preflight fails and says so.
refused() {
    if preflight; then
        fail "accepted a host that should fail with '$1'"
    fi
    grep -qF -- "$1" "$tmp/err" || fail "expected '$1', got: $(cat "$tmp/err")"
}
passes() {
    preflight || fail "refused a good host: $(cat "$tmp/err")"
}

# Every missing tool is named at once. Only the stubs are on PATH here.
mkdir -p "$work"
stub git 'exit 0'
stub gh 'exit 0'
if PATH="$stubs" "$BASH" "$here/preflight.sh" "$work" "$url" 2>"$tmp/err"; then
    fail "accepted a host without podman and git-lfs"
fi
grep -qx 'preflight: not installed: git-lfs podman' "$tmp/err" || fail "missing tools: $(cat "$tmp/err")"

# <workspace GB free> <storage GB free> <storage filesystem>; the workspace is on /dev/a.
disk() {
    stub df "case \"\$*\" in *storage) echo '$3 $2' ;; *) echo '/dev/a $1' ;; esac"
}
# <exit status of "podman image exists">
podman_stub() {
    stub podman "case \"\$1\" in info) echo '$tmp/storage' ;; image) exit $1 ;; *) exit 9 ;; esac"
}
stub git-lfs 'exit 0'
stub du "printf '0\t%s\n' '$work'"
podman_stub 1

# One filesystem holds both, or each holds its own share.
disk 60 60 /dev/a
passes
(cd "$here" && PATH="$stubs:$PATH" "$BASH" preflight.sh "$work" "$url") || fail "refused when run by bare name"
disk 59 59 /dev/a
refused "59 GB free and the build needs about 60 GB"
disk 40 20 /dev/b
passes
disk 39 20 /dev/b
refused "$work has 39 GB free and the build needs about 40 GB"
disk 40 19 /dev/b
refused "$tmp/storage has 19 GB free and the build needs about 20 GB"

# A resumed build needs only the rest, and a finished one nothing.
stub du "printf '35\t%s\n' '$work'"
disk 25 25 /dev/a
passes
podman_stub 0
disk 5 5 /dev/a
passes
disk 4 4 /dev/a
refused "4 GB free and the build needs about 5 GB"
mkdir "$work/out"
touch "$work/out/CarlaUE4-Linux-Shipping"
disk 0 0 /dev/a
passes

# No engine access is refused with git's error and the linking steps, unless the
# engine is already here.
stub git 'echo "remote: Repository not found." >&2; exit 128'
refused "https://www.epicgames.com/account/connections"
grep -q 'Repository not found' "$tmp/err" || fail "git's error was hidden"
mkdir "$work/engine"
passes

echo "preflight.test.sh: ok"
