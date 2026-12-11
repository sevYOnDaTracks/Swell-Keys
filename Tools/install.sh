#!/bin/zsh
# Installs the built plug-ins for the current user, then checks the AU with auval.
set -e
cd "$(dirname "$0")/.."
A=build/SwellKeys_artefacts/Release
mkdir -p ~/Library/Audio/Plug-Ins/VST3 ~/Library/Audio/Plug-Ins/Components
rm -rf ~/Library/Audio/Plug-Ins/VST3/"SWELL KEYS.vst3" ~/Library/Audio/Plug-Ins/Components/"SWELL KEYS.component"
cp -R "$A/VST3/SWELL KEYS.vst3" ~/Library/Audio/Plug-Ins/VST3/
cp -R "$A/AU/SWELL KEYS.component" ~/Library/Audio/Plug-Ins/Components/
killall -9 AudioComponentRegistrar 2>/dev/null || true
sleep 2
auval -v aumu Skys Swel | tail -3
echo "Standalone: $A/Standalone/SWELL KEYS.app (copy it to /Applications if you want)"
