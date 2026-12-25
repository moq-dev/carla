# [M] Add offline C/C++ ABI checks and mock-RHI plugin tests to CI

## Goal

`just ci` and `.github/workflows/check.yml` verify `include/carla_bridge.h` in
C11 and C++17, lint `patches/*.patch`, and compile and unit-test
`plugin/MoqBridge/` against minimal mock UE4/Vulkan headers without Epic
UnrealEngine sources or a GPU.

## Plan

Settled in the 2026-12-25 audit (maintainer authorized decisions):

- Fix `justfile` to run `shellcheck ./*.sh` instead of unquoted `*.sh`,
  matching `.github/workflows/check.yml`.
- Add C11 and C++17 header checks (`cc -fsyntax-only -std=c11 -Wall -Wextra -Werror`
  and `c++ -fsyntax-only -std=c++17 -Wall -Wextra -Werror` on
  `include/carla_bridge.h`) and patch validation (`git apply --stat` / non-empty
  checks on `patches/*.patch`) to `just ci` and `.github/workflows/check.yml`.
- Add a self-contained mock-RHI test harness outside `plugin/MoqBridge/` (so
  `compile.sh`'s overlay remains untouched) stubbing the small surface of UE4
  and Vulkan types used by `MoqBridgeCamera.cpp` and `MoqBridgeModule.cpp`.
  Compile `MoqBridgeCamera.cpp` with `-Wall -Wextra -Werror` and unit-test:
  - slot lifecycle (fresh, encoded, skipped) and timeline signal ordering,
  - `Abandon` / `Cancel` before submission vs `Fail` after partial submission,
  - `bUnsignaledCopy` teardown fallback and partial-init cleanup,
  - null/bounds/dimension/render-pass/layout refusal paths, and
  - `LoadApi` error handling.
- Document `just ci` and enabling `.githooks/pre-push` (`git config core.hooksPath .githooks`)
  in `README.md`.

Public API: none. Wire: none.

## Related

- [Harden MoqBridge Vulkan RHI sync, bounds, and teardown](/quest/m0/plugin-vulkan-safety.md) - adds the safety guards this harness verifies offline
