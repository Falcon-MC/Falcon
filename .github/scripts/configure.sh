#!/usr/bin/env bash
# Configures the build folder as every ci job does; more cmake options may follow.
set -euo pipefail

options=("$@")
if [ "$(uname)" = Darwin ]; then
    options+=("-DOPENSSL_ROOT_DIR=$(brew --prefix openssl@3)")
fi
ccache -z > /dev/null
cmake -S . -B build -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_C_COMPILER_LAUNCHER=ccache \
    -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
    -DCMAKE_EXPORT_COMPILE_COMMANDS=ON \
    "${options[@]}"
