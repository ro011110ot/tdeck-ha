#!/usr/bin/env bash
# Build the Rust spike against the ESP-IDF v5.5.7 installed by the Espressif installer.
set -eo pipefail
cd "$(dirname "$0")"
# Order matters: the ESP-IDF GCC must come before the one installed by espup.
. "$HOME/export-esp.sh"
. "$HOME/.espressif/tools/activate_idf_v5.5.7.sh"
# esp-idf-sys rejects the installer's idf.py shim and needs the original on PATH.
export PATH="$IDF_PATH/tools:$PATH"
sysroot="$(xtensa-esp32s3-elf-gcc -print-sysroot)"
export BINDGEN_EXTRA_CLANG_ARGS_xtensa_esp32s3_espidf="-isystem $sysroot/include"
unset CC CXX
exec cargo build --release "$@"
