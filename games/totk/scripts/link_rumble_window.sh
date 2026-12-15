#!/bin/zsh
# Builds the window for the rumble of Link's moves (link_rumble_window.m) as games/totk/build/Link Rumble.app and opens it;
# --build only builds.
set -e
here=${0:A:h}; app="$here/../build/Link Rumble.app"
mkdir -p "$app/Contents/MacOS"
cat > "$app/Contents/Info.plist" <<'P'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict><key>CFBundleIdentifier</key><string>org.macnativegames.link-rumble</string><key>CFBundleName</key><string>Link Rumble</string>
<key>CFBundleExecutable</key><string>link-rumble</string><key>CFBundlePackageType</key><string>APPL</string><key>NSHighResolutionCapable</key><true/></dict></plist>
P
xcrun clang -std=gnu11 -fobjc-arc -O2 -Wall -Wextra -Werror -Wno-deprecated-declarations "$here/link_rumble_window.m" -framework Cocoa -framework CoreAudio -framework IOKit -o "$app/Contents/MacOS/link-rumble"
codesign --force --sign - -r='designated => identifier "org.macnativegames.link-rumble"' "$app"
[[ $1 == --build ]] || open "$app"
