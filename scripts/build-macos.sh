#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
cmake --preset macos -DPython3_EXECUTABLE="$(brew --prefix python@3.12)/bin/python3.12" "$@"
cmake --build --preset macos-release --parallel 6
ctest --preset macos-release --output-on-failure
