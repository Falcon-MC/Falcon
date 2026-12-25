#!/usr/bin/env bash
# Prints the cmake options that build for Apple silicon on any Mac. GitHub is short of arm Macs and cancels the jobs
# that wait too long for one: its Intel Macs compile the same program, they only cannot run it.
set -euo pipefail

openssl="${RUNNER_TEMP:-/tmp}/openssl-arm64"
if [ ! -d "$openssl" ]; then
    # brew only installs what the machine itself can run: its arm build is taken from where brew would get it
    read -r url sha256 <<< "$(curl -fsSL --retry 3 https://formulae.brew.sh/api/formula/openssl@3.json |
        jq -r '.bottle.stable.files.arm64_sequoia | .url + " " + .sha256')"
    rm -rf "$openssl.new"
    mkdir -p "$openssl.new"
    curl -fsSL --retry 3 -H "Authorization: Bearer QQ==" -o "$openssl.tar.gz" "$url"
    echo "$sha256  $openssl.tar.gz" | shasum -a 256 -c - >&2
    tar xzf "$openssl.tar.gz" -C "$openssl.new" --strip-components 2

    # its libraries are named with placeholders brew fills in: the server must look for them where brew puts them on
    # an arm Mac
    installed=/opt/homebrew/opt/openssl@3/lib
    crypto="$openssl.new/lib/libcrypto.3.dylib"
    ssl="$openssl.new/lib/libssl.3.dylib"
    chmod u+w "$crypto" "$ssl"
    install_name_tool -id "$installed/libcrypto.3.dylib" "$crypto" >&2
    install_name_tool -id "$installed/libssl.3.dylib" \
        -change "$(otool -L "$ssl" | awk '/libcrypto/ {print $1}')" "$installed/libcrypto.3.dylib" "$ssl" >&2
    mv "$openssl.new" "$openssl"
fi

echo "-DCMAKE_SYSTEM_NAME=Darwin -DCMAKE_SYSTEM_PROCESSOR=arm64 -DCMAKE_OSX_ARCHITECTURES=arm64" \
    "-DOPENSSL_ROOT_DIR=$openssl"
