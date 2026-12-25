#!/usr/bin/env just --justfile

# Using Just: https://github.com/casey/just?tab=readme-ov-file#installation

# List all of the available commands.
default:
	just --list

# Run what CI runs, the offline checks: no CARLA, GPU, or Epic access.
# Tools come from PATH when present, as on CI, and otherwise from nixpkgs.
ci:
	@if command -v shellcheck >/dev/null; then shellcheck ./*.sh; else nix shell nixpkgs#shellcheck -c shellcheck ./*.sh; fi
	./sources.test.sh
	./preflight.test.sh
	./patches.test.sh
	@if command -v cc >/dev/null && command -v c++ >/dev/null; then ./plugin.test.sh; else nix shell nixpkgs#gcc -c ./plugin.test.sh; fi
