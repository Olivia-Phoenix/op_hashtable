#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
cmake -S . -B build/wsl -G Ninja \
  -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_C_COMPILER=gcc \
  -DOH_WARNINGS_AS_ERRORS=ON
cmake --build build/wsl
if [ "${1:-}" != "" ]; then
  ctest --test-dir build/wsl --output-on-failure -R "$1"
else
  ctest --test-dir build/wsl --output-on-failure
fi
