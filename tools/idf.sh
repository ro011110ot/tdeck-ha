#!/usr/bin/env bash
# Run a command inside the ESP-IDF v6.1.1 environment, for example:
#   tools/idf.sh idf.py build
# The Espressif installer created no activation script for v6.1.1 on this machine,
# so the environment is assembled here from the installed tools.
set -euo pipefail
# In CI the official container has set up everything already.
if [[ "${TDECK_IDF_ACTIVE:-}" == 1 ]]; then
    export IDF_CCACHE_ENABLE=1
    unset CC CXX
    exec "$@"
fi
tools="${IDF_TOOLS_PATH:-$HOME/.espressif/tools}"
export IDF_TOOLS_PATH="$tools"
export IDF_PATH="${TDECK_IDF_PATH:-$HOME/.espressif/v6.1.1/esp-idf}"
export IDF_PYTHON_ENV_PATH="$tools/python/v6.1.1/venv"
export ESP_ROM_ELF_DIR="$tools/esp-rom-elfs/20260528/"
export ESP_IDF_VERSION=6.1
gcc="$tools/xtensa-esp-elf/esp-15.2.0_20251204/xtensa-esp-elf/bin"
export PATH="$IDF_PYTHON_ENV_PATH/bin:$gcc:$IDF_PATH/tools:$PATH"
# Speeds up rebuilds; the build system ignores it if ccache is not installed.
export IDF_CCACHE_ENABLE=1
# A CC/CXX from the shell (clang) must not leak into the cross build.
unset CC CXX
exec "$@"
