#!/bin/zsh
# Removes Swell Keys from this Mac. The sample library is never touched.
# --all also removes the settings, the library index and the licence file.
rm -rf ~/Library/Audio/Plug-Ins/VST3/"Swell Keys.vst3" ~/Library/Audio/Plug-Ins/Components/"Swell Keys.component" /Applications/"Swell Keys.app" ~/Library/Audio/Plug-Ins/VST3/"SWELL KEYS.vst3" ~/Library/Audio/Plug-Ins/Components/"SWELL KEYS.component"
if [[ "$1" == "--all" ]]; then
  rm -rf ~/Library/"Application Support/Swell Audio/Swell Keys"
  rm -f ~/Library/"Application Support/Swell Audio/Licences/swell-keys.swell-licence"
fi
killall -9 AudioComponentRegistrar 2>/dev/null || true
echo "Swell Keys removed."
