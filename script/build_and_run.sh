#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
mode="${1:-run}"
case "$mode" in
 run|--debug|--logs|--telemetry|--verify) ;;
 *) echo "Usage: $0 [run|--debug|--logs|--telemetry|--verify]" >&2; exit 2 ;;
esac
case "$(uname -s)" in
 Darwin) ;;
 Linux)
  [[ "$mode" == run ]] || { echo "Only run is supported on Linux" >&2; exit 2; }
  ./scripts/build-linux.sh Release
  exec ./build/bin/Release/SingLilt
  ;;
 MINGW*|MSYS*|CYGWIN*)
  [[ "$mode" == run ]] || { echo "Only run is supported on Windows" >&2; exit 2; }
  pwsh.exe -NoProfile -File scripts/build.ps1 -Configuration Release -CiTests
  exec ./build/bin/Release/SingLilt.exe
  ;;
 *) echo "Unsupported desktop platform" >&2; exit 2 ;;
esac
./scripts/build-macos.sh
app="$(pwd)/build/bin/Release/SingLilt.app"
# Relinking restores development library paths and invalidates the bundle seal.
if ! /usr/bin/codesign --verify --deep --strict "$app" >/dev/null 2>&1; then
 ./scripts/deploy-macos.sh "$app"
fi
case "$mode" in
 run) /usr/bin/open -n "$app" ;;
 --debug) lldb -- "$app/Contents/MacOS/SingLilt" ;;
 --logs|--telemetry) /usr/bin/open -n "$app"; /usr/bin/log stream --info --predicate 'process == "SingLilt"' ;;
 --verify)
  "$app/Contents/MacOS/SingLilt" &
  launch_pid=$!
  trap 'kill "$launch_pid" 2>/dev/null || true; wait "$launch_pid" || true' EXIT
  sleep 1
  kill -0 "$launch_pid"
  ;;
esac
