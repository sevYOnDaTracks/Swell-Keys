#!/bin/zsh
# Installs the built plug-ins for the current user, then checks the AU with auval.
set -e
cd "$(dirname "$0")/.."
A=build/SwellKeys_artefacts/Release
P=~/Library/Audio/Plug-Ins
mkdir -p $P/VST3 $P/Components
# Old 0.1.0 bundle names (all capitals) are removed so the host does not list the plug-in twice.
rm -rf $P/VST3/"SWELL KEYS.vst3" $P/Components/"SWELL KEYS.component"
rm -rf $P/VST3/"Swell Keys.vst3" $P/Components/"Swell Keys.component"
cp -R "$A/VST3/Swell Keys.vst3" $P/VST3/
cp -R "$A/AU/Swell Keys.component" $P/Components/
killall -9 AudioComponentRegistrar 2>/dev/null || true
sleep 2
auval -v aumu Skys Swel | tail -3
echo "Standalone: $A/Standalone/Swell Keys.app (copy it to /Applications if you want)"
