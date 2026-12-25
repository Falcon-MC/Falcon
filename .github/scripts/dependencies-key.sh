#!/usr/bin/env bash
# Prints a hash of what the dependencies are: their addresses, versions and checksums in the cmake files, and the cmake
# that unpacks them. Nothing else in those files changes it, so the copy of the dependencies is only made again when
# one of them really moves. The two repositories followed on their main branch are brought up to date by cmake itself.
set -euo pipefail

{
    cmake --version | head -n 1
    grep -hE '^[[:space:]]*(GIT_REPOSITORY|GIT_TAG|URL|URL_HASH|set\(FALCON_WASMTIME_)' \
        CMakeLists.txt Falcon.*/CMakeLists.txt | tr -d '\r'
} | if command -v sha256sum > /dev/null; then sha256sum; else shasum -a 256; fi | cut -c1-16
