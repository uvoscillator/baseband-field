#!/bin/bash
# Builds the plugin and puts it into the VCV Rack 2 folder. Run in Terminal: bash install-mac.command
set -e
# System tools only: conda/radioconda replace the compiler and make
export PATH=/usr/bin:/bin:/usr/sbin:/sbin
unset CC CXX CPP LD CFLAGS CXXFLAGS CPPFLAGS LDFLAGS FLAGS SDKROOT RACK_DIR MAKEFLAGS
SRC="$(cd "$(dirname "$0")" && pwd)"
SLUG=BasebandField
# All output goes both to the screen and to a log next to this script
exec > >(tee "$SRC/install-log.txt") 2>&1
date; sw_vers; uname -m
VERSION=2.7.3
fail() { echo; echo "ERROR: $1"; exit 1; }

[ "$(uname -s)" = Darwin ] || fail "this script is for macOS only"
if ! xcode-select -p >/dev/null 2>&1; then
	xcode-select --install || true
	fail "Command Line Tools are required. Install them in the window that opened, then run this script again"
fi
case "$(uname -m)" in arm64) CPU=arm64 ;; *) CPU=x64 ;; esac

# Spaces in paths break make, so the build runs away from the sources
WORK="$HOME/.baseband-field-build"
# The plugin used to be called Spectral Modular: reuse the SDK it has already downloaded
[ -d "$WORK" ] || { [ -d "$HOME/.spectral-modular-build" ] && mv "$HOME/.spectral-modular-build" "$WORK"; } || true
mkdir -p "$WORK"
if [ ! -f "$WORK/Rack-SDK/plugin.mk" ]; then
	echo "Downloading the Rack SDK..."
	OK=
	for N in "latest-mac-$CPU" "latest-mac-x64+arm64" "2.6.6-mac-$CPU" "2.6.6-mac-x64+arm64" "2.6.1-mac-$CPU" "2.5.0-mac-$CPU"; do
		if curl -fsSL -o "$WORK/sdk.zip" "https://vcvrack.com/downloads/Rack-SDK-$N.zip" && unzip -tq "$WORK/sdk.zip" >/dev/null 2>&1; then OK=1; break; fi
	done
	[ -n "$OK" ] || fail "the SDK did not download. Get the Rack SDK for Mac from vcvrack.com/downloads and unpack it so that this file exists: $WORK/Rack-SDK/plugin.mk"
	unzip -qo "$WORK/sdk.zip" -d "$WORK"
	[ -f "$WORK/Rack-SDK/plugin.mk" ] || fail "there is no plugin.mk in the SDK archive"
fi

rm -rf "$WORK/src"
mkdir -p "$WORK/src"
cp -R "$SRC/src" "$SRC/res" "$SRC/plugin.json" "$SRC/LICENSE" "$WORK/src/"
cd "$WORK/src"
echo "Building..."
# SLUG and VERSION are given explicitly so that jq is not needed
make -j4 -f "$WORK/Rack-SDK/plugin.mk" SOURCES="$(echo src/*.cpp)" RACK_DIR="$WORK/Rack-SDK" SLUG=$SLUG VERSION=$VERSION plugin.dylib || fail "the build failed, see the log: $SRC/install-log.txt"
install_name_tool -change libRack.dylib /tmp/Rack2/libRack.dylib plugin.dylib
codesign -f -s - plugin.dylib

USERDIR="$HOME/Library/Application Support/Rack2"
[ -d "$USERDIR" ] || { [ -d "$HOME/Documents/Rack2" ] && USERDIR="$HOME/Documents/Rack2"; }
DEST="$USERDIR/plugins-mac-$CPU/$SLUG"
# The plugin is installed as a new file, never over the old one: macOS remembers the old signature
# and kills (Killed: 9) any program that opens a file overwritten in place.
NEW="$USERDIR/.$SLUG-new"
rm -rf "$NEW"
mkdir -p "$NEW" "$(dirname "$DEST")"
cp -R plugin.dylib plugin.json res LICENSE "$NEW/"
[ ! -d "$SRC/ethers" ] || cp -R "$SRC/ethers" "$NEW/"
codesign --verify "$NEW/plugin.dylib" || fail "the plugin signature does not match, see the log: $SRC/install-log.txt"
rm -rf "$DEST"
mv "$NEW" "$DEST"
echo
echo "Done: $DEST (version $VERSION)"
OLD="$USERDIR/plugins-mac-$CPU/SpectralModular"
if [ -d "$OLD" ]; then echo; echo "Note: Spectral Modular, the former version, is still installed, so old patches keep working."; echo "When you no longer need it, delete: $OLD"; fi
if pgrep -x Rack >/dev/null; then echo "Rack is running now: quit it and start it again"; fi
echo "Restart VCV Rack and open a patch from the patches folder"
