#!/bin/sh
# Linux release: ./release.sh [version] makes Splashdown-<version>-Linux-x64.tar.gz from the Linux build.
# No game code goes in it: the first start builds that from the player's copy.
set -e
cd "$(dirname "$0")"
NAME=Splashdown-Linux-x64
[ -n "$1" ] && NAME="Splashdown-$1-Linux-x64"
OUT=${OUT:-out/build/linux-release}
[ -x "$OUT/Splashdown" ] || ./build.sh
SDK=$(cat "$OUT/sdk_dir.txt")
STAGE=$(mktemp -d)
DIR="$STAGE/$NAME"
mkdir -p "$DIR/assets" "$DIR/compiler"
cp "$OUT/Splashdown" "$OUT/libdxcompiler.so" "$OUT/libdxil.so" recomplauncher.json README.md "$SDK/THIRD_PARTY.txt" "$DIR/"
# the compiler folder without its work folder
for part in xbe_recomp config include xdk; do cp -r "$OUT/compiler/$part" "$DIR/compiler/"; done
strip "$DIR/Splashdown" "$DIR/compiler/xbe_recomp"
chmod 755 "$DIR/Splashdown" "$DIR/compiler/xbe_recomp"
tar -C "$STAGE" --owner=0 --group=0 -czf "$NAME.tar.gz" "$NAME"
rm -r "$STAGE"
echo "$NAME.tar.gz"
