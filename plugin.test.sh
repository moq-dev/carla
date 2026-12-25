#!/usr/bin/env bash
# Offline test for include/carla_bridge.h and plugin/MoqBridge: the header is
# valid C11 and C++17 on its own, and the module's real sources compile without
# warnings and pass tests/plugin against mock Unreal headers, a modeled GPU and
# a modeled bridge. Needs Linux and a C and C++ compiler (CC and CXX override cc
# and c++).
# Usage: ./plugin.test.sh [test name substring]
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
tests="$here/tests/plugin"
header="$here/include/carla_bridge.h"
cc=${CC:-cc}
cxx=${CXX:-c++}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

warnings=(-Wall -Wextra -Werror)
"$cc" -fsyntax-only -x c -std=c11 "${warnings[@]}" "$header"
"$cxx" -fsyntax-only -x c++ -std=c++17 "${warnings[@]}" "$header"

flags=("${warnings[@]}" -g -O1 '-fsanitize=address,undefined' -fno-sanitize-recover=all -DMOQBRIDGE_API=
    -I"$tests" -I"$tests/unreal" -I"$here/include" -I"$here/plugin/MoqBridge/Public")

# The library the plugin loads, then one missing each entry point in turn,
# which goes by another name there.
"$cc" -std=c11 "${warnings[@]}" -shared -fPIC -I"$here/include" -o "$tmp/libcarla_bridge.so" "$tests/bridge.c"
symbols=()
for symbol in open import wanted acquire submit cancel fail close; do
    symbols+=("carla_bridge_source_$symbol")
done
for symbol in "${symbols[@]}" carla_bridge_abi_version carla_bridge_error; do
    "$cc" -std=c11 "${warnings[@]}" -shared -fPIC -I"$here/include" "-D$symbol=missing" \
        -o "$tmp/without_$symbol.so" "$tests/bridge.c"
done

# Unreal 4.26 compiles its modules as C++14.
sources=("$here"/plugin/MoqBridge/Private/*.cpp "$tests/unreal/Core.cpp" "$tests"/*.cpp)
objects=()
pids=()
for source in "${sources[@]}"; do
    object="$tmp/$(basename "$source").o"
    "$cxx" -std=c++14 "${flags[@]}" -c -o "$object" "$source" &
    pids+=("$!")
    objects+=("$object")
done
for pid in "${pids[@]}"; do
    wait "$pid"
done
# The library's calls resolve to the model inside the executable.
"$cxx" -fsanitize=address,undefined -rdynamic -o "$tmp/test" "${objects[@]}" -ldl
# Without address randomization: AddressSanitizer in GCC 13, Ubuntu 24.04's,
# crashes at startup when the kernel's places a mapping where its shadow goes.
setarch -R "$tmp/test" "$tmp" "$@"

echo "plugin.test.sh: ok"
