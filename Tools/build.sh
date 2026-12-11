#!/bin/zsh
# Builds Swell Keys (VST3, AU, Standalone) in Release and runs the offline tests.
# Usage: Tools/build.sh [library folder]      (-DCMAKE_OSX_ARCHITECTURES="arm64;x86_64" for a Universal Binary)
set -e
cd "$(dirname "$0")/.."
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target SwellKeys_VST3 SwellKeys_AU SwellKeys_Standalone SwellKeysTests SwellKeysHostTest SwellKeysRender -j "$(sysctl -n hw.ncpu)"
./build/SwellKeysTests_artefacts/Release/SwellKeysTests ${1:+"$1"}
