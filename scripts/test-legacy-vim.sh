#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
BUILD_DIR=build-legacy
cmake -G Ninja -S . -B "$BUILD_DIR" -DVIMF_LEGACY_VIM=ON -DVIMF_BUILD_TESTS=ON
if ! grep -Fxq '#define VIMF_LEGACY_VIM 1' "$BUILD_DIR/generated/BuildConfig.h"; then
  echo "Legacy Vim defaults were not selected by CMake" >&2
  exit 1
fi
cmake --build "$BUILD_DIR" --target vimfy_unit_tests vimfy_approval_tests vimficiency vimfy_journal
VIMFY_BUILD_DIR="$BUILD_DIR" scripts/vimfy_tests unit
VIMFY_BUILD_DIR="$BUILD_DIR" scripts/vimfy_tests approval
VIMFY_BUILD_DIR="$BUILD_DIR" scripts/vimfy_tests lua
