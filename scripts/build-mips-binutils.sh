#!/usr/bin/env bash
# Builds GNU binutils (as, ld, objcopy) for mipsel-linux-gnu inside MSYS2 UCRT64, into tools/mipsel/.
#
# wifi-sdr assembles the small MIPS16e2 programs that run on the Wi-Fi chip at build time and needs these three
# tools. MSYS2 has no package for them, so they are built once from the GNU source (about 10 minutes).
# Run from an MSYS2 UCRT64 shell, or through build.ps1.
set -euo pipefail

VER="${BINUTILS_VERSION:-2.45}"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
PREFIX="$ROOT/tools/mipsel"
WORK="$ROOT/build/_binutils"
TARGET=mipsel-linux-gnu

if [ -x "$PREFIX/bin/$TARGET-as.exe" ] && [ -x "$PREFIX/bin/$TARGET-ld.exe" ] && [ -x "$PREFIX/bin/$TARGET-objcopy.exe" ]; then
  echo "mipsel binutils already built: $PREFIX"
  exit 0
fi

mkdir -p "$WORK"
cd "$WORK"
TARBALL="binutils-$VER.tar.xz"
if [ ! -f "$TARBALL" ]; then
  wget -q "https://ftp.gnu.org/gnu/binutils/$TARBALL" -O "$TARBALL.part"
  mv "$TARBALL.part" "$TARBALL"
fi
[ -d "binutils-$VER" ] || tar xf "$TARBALL"

mkdir -p obj
cd obj
if [ ! -f Makefile ]; then
  "../binutils-$VER/configure" --target="$TARGET" --prefix="$PREFIX" \
    --disable-nls --disable-werror --disable-gdb --disable-gdbserver --disable-sim --disable-gprofng \
    --disable-gprof --disable-gold --disable-plugins --disable-shared --enable-static \
    --without-zstd --with-system-zlib=no
fi
# MAKEINFO=true: no documentation. -static: the tools then run without the MSYS2 runtime DLLs on PATH.
make -j"$(nproc)" MAKEINFO=true LDFLAGS=-static all-gas all-ld all-binutils
make MAKEINFO=true LDFLAGS=-static install-gas install-ld install-binutils
"$PREFIX/bin/$TARGET-as.exe" --version | head -1
echo "mipsel binutils installed: $PREFIX"
