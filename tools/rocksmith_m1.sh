#!/bin/bash
# Run from the feature checkout. Never switch branches or install plugins.
set -euo pipefail
cd "$(dirname "$0")/.."
if [[ $(uname -s) != Darwin || $(uname -m) != arm64 ]]; then
  echo "Run in a native Apple Silicon Mac terminal." >&2
  exit 1
fi
echo "Audio devices reported by macOS"
system_profiler SPAudioDataType | grep -Ei 'rocksmith|real tone|apollo|input channels|sample(rate| rate)' || true
for folder in "$HOME/Applications" /Applications; do
  for game in "$folder"/RS*Re-ARMed*.app "$folder"/Steam.app; do
    if [[ -d "$game" ]]; then echo "Found $game"; fi
  done
done
if [[ ${1:-} == --check ]]; then exit 0; fi
command -v cmake >/dev/null || { echo "Install CMake 3.22 or later."; exit 1; }
xcrun --find clang++ >/dev/null
build=build-rocksmith-arm64
cmake -S . -B "$build" -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=arm64
cmake --build "$build" --config Release --target GHSFXCompanion_Standalone --parallel 2
app="$build/GHSFXCompanion_artefacts/Release/Standalone/GHS FX Companion.app"
lipo -verify_arch arm64 "$app/Contents/MacOS/GHS FX Companion"
/usr/libexec/PlistBuddy -c 'Print :NSMicrophoneUsageDescription' "$app/Contents/Info.plist"
open "$app"
