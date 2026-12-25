#!/usr/bin/env bash
# Installs ninja and ccache from their own releases: brew has no build of them for Intel Macs left, and takes longer
# to compile them than Falcon takes.
set -euo pipefail

fetch() {
    curl -fsSL --retry 3 -o "$1" "$2"
    echo "$3  $1" | shasum -a 256 -c -
}

cd "$(mktemp -d)"
fetch ccache.tar.gz https://github.com/ccache/ccache/releases/download/v4.14.4/ccache-4.14.4-darwin.tar.gz \
    de1429cbcd37d761c5b01153aa99f6f7df7b9a6796d0bd6661bea72782954c72
fetch ninja.zip https://github.com/ninja-build/ninja/releases/download/v1.13.2/ninja-mac.zip \
    c99048673aa765960a99cf10c6ddb9f1fad506099ff0a0e137ad8960a88f321b
tar xzf ccache.tar.gz
unzip -q ninja.zip
sudo mkdir -p /usr/local/bin
sudo install -m 755 ccache-4.14.4-darwin/ccache ninja /usr/local/bin/
