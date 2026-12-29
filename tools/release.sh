#!/usr/bin/env bash
# Build the release images from the committed source into dist/:
#   tools/release.sh
# Uses its own build folder and only sdkconfig.defaults, never a local sdkconfig.
set -euo pipefail
cd "$(dirname "$0")/.."
if [[ -n "$(git status --porcelain)" && "${ALLOW_DIRTY:-}" != 1 ]]; then
    echo "Commit or stash the changes first (ALLOW_DIRTY=1 for a test build)" >&2
    exit 1
fi
version="$(sed -n 's/^project(tdeck_ha VERSION \(.*\))$/\1/p' firmware/CMakeLists.txt)"
build="$PWD/firmware/build/release"
name="tdeck-ha-$version"
rm -rf "$build"
mkdir -p "$build" dist
idf=(tools/idf.sh idf.py -C firmware -B "$build" -D "SDKCONFIG=$build/sdkconfig")
"${idf[@]}" reconfigure >"$build/build.log" 2>&1 || { tail -30 "$build/build.log"; exit 1; }
tools/idf.sh ninja -C "$build" -j"${JOBS:-3}" >>"$build/build.log" 2>&1 ||
    { tail -30 "$build/build.log"; exit 1; }
"${idf[@]}" merge-bin -o merged.bin >>"$build/build.log" 2>&1
if grep -aq "$HOME" "$build/tdeck_ha.bin" "$build/merged.bin"; then
    echo "The images contain a path of this computer" >&2
    exit 1
fi
cp "$build/tdeck_ha.bin" "dist/$name-launcher.bin"
cp "$build/merged.bin" "dist/$name-full-flash.bin"
cp "$build/tdeck_ha.elf" "dist/$name.elf" # Decodes crash logs.
(cd dist && sha256sum "$name-launcher.bin" "$name-full-flash.bin" | tee SHA256SUMS)
