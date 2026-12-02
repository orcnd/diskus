#!/bin/sh
# Renders one view of the app to a PNG without touching the screen, then quits.
#   scripts/snapshot.sh <view> <folder-to-scan> <out.png>
#   view: explorer | big | changes | cleanup | junk | dups | basket | welcome
set -eu
view="$1"; folder="$2"; out="$3"
app="$(dirname "$0")/../build/Diskus.app/Contents/MacOS/Diskus"
if [ "$view" = "welcome" ]; then
  DISKUS_SNAPSHOT="$out" "$app"
else
  DISKUS_SNAPSHOT="$out" DISKUS_VIEW="$view" "$app" "$folder"
fi
echo "$out"
