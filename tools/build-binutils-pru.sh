#!/bin/bash
# Build GNU binutils for the PRU target into one folder, for build hosts that
# have no binutils-pru package (the BeagleBone images do: apt install binutils-pru).
# SPDX-License-Identifier: MIT
#
# Usage: tools/build-binutils-pru.sh <dest-dir>
#   then: export PATH=<dest-dir>/pru/bin:$PATH   (or make PRU_CROSS=<dest-dir>/pru/bin/pru-)
# Needs: curl, gpgv, a C compiler, make. Remove everything with: rm -rf <dest-dir>
set -euo pipefail
VER=2.41
DEST=${1:?usage: $0 <dest-dir>}
mkdir -p "$DEST/src"
DEST=$(cd "$DEST" && pwd)
cd "$DEST/src"
curl -fLO "https://ftp.gnu.org/gnu/binutils/binutils-$VER.tar.xz"
curl -fLO "https://ftp.gnu.org/gnu/binutils/binutils-$VER.tar.xz.sig"
curl -fLO "https://ftp.gnu.org/gnu/gnu-keyring.gpg"
gpgv --keyring ./gnu-keyring.gpg "binutils-$VER.tar.xz.sig" "binutils-$VER.tar.xz"
tar xf "binutils-$VER.tar.xz"
mkdir -p build
cd build
"../binutils-$VER/configure" --target=pru --prefix="$DEST/pru" --disable-nls --disable-werror MAKEINFO=true
make -j"$(nproc)" MAKEINFO=true
make install MAKEINFO=true
echo "done: $DEST/pru/bin"
