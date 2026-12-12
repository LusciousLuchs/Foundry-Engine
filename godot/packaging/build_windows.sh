#!/bin/bash
# Builds the Windows release of Flight Deck from Linux:
#   dist/FlightDeck/                         the game (FlightDeck.exe with the data embedded, the extension DLL)
#   dist/FlightDeck-<version>-win64.zip      portable build (also what to add to Steam for Proton)
#   dist/FlightDeck-<version>-Setup.exe      installer
#
# Needs: cmake, mingw-w64 (x86_64-w64-mingw32-g++-posix), Godot 4.8 with its export templates installed,
# makensis (NSIS 3) and zip.   GODOT=/path/to/godot VERSION=1.0.0 packaging/build_windows.sh
set -euo pipefail
cd "$(dirname "$0")/.."
GODOT=${GODOT:-godot}
VERSION=${VERSION:-$(sed -n 's/^config\/version="\(.*\)"/\1/p' project/project.godot)}
JOBS=${JOBS:-$(nproc)}

echo "== extension (Windows, release)"
cmake -B build-win-rel -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64.cmake -DCMAKE_BUILD_TYPE=Release -DGODOTCPP_TARGET=template_release >/dev/null
cmake --build build-win-rel --target flight_deck -j"$JOBS"

echo "== export"
"$GODOT" --headless --path project --import >/dev/null 2>&1 || true
rm -rf dist && mkdir -p dist/FlightDeck
"$GODOT" --headless --path project --export-release "Windows Desktop" ../dist/FlightDeck/FlightDeck.exe
test -f dist/FlightDeck/FlightDeck.exe
test -f dist/FlightDeck/libflight_deck.windows.template_release.x86_64.dll
cp packaging/PLAYING.txt dist/FlightDeck/
# Windows line endings for the text file people open in Notepad
sed -i 's/$/\r/' dist/FlightDeck/PLAYING.txt

echo "== portable zip"
(cd dist && zip -qr "FlightDeck-$VERSION-win64.zip" FlightDeck)

echo "== installer"
makensis -V2 -DVERSION="$VERSION" -DSRCDIR=../dist/FlightDeck -DOUTFILE="../dist/FlightDeck-$VERSION-Setup.exe" packaging/installer.nsi
ls -la dist
