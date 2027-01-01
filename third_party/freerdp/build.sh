#!/bin/bash
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Build FreeRDP, OpenSSL and zlib as static libraries.
#
#   third_party/freerdp/build.sh TARGET PREFIX [WORK]
#
#   TARGET  winxp or win7-x64, with clang-retro
#           macos11-x86_64 or macos11-arm64, on a Mac
#           linux, for the processor of this computer, with $CC (default: cc)
#   PREFIX  the directory for the result, for CMAKE_PREFIX_PATH
#   WORK    the directory for the sources and the object files (default: a
#           temporary directory)
#
# Needs git, make, perl, ninja and CMake. Refer to docs/building.md.
set -euo pipefail
target=${1:?usage: build.sh TARGET PREFIX [WORK]}
mkdir -p "${2:?usage: build.sh TARGET PREFIX [WORK]}"
prefix=$(cd "$2" && pwd)
if [ -n "${3:-}" ]; then
  mkdir -p "$3"
  work=$(cd "$3" && pwd)
else
  work=$(mktemp -d)
  trap 'rm -rf "$work"' EXIT
fi
here=$(cd "$(dirname "$0")" && pwd)

# The settings for each target:
#   cc, ar, ranlib   the commands for the compiler and the archive tools
#   ssl_target       the name of the target in OpenSSL
#   ssl_dir          the directory for the settings of OpenSSL
#   ssl_options      the options for OpenSSL
#   cmake_options    more options for FreeRDP
ar=ar ranlib=ranlib ssl_dir=/etc/ssl
ssl_options=(no-shared no-tests no-apps no-module no-docs no-quic no-legacy no-async no-dso
  no-engine no-autoload-config)
# Without these, FreeRDP uses each library that it finds on this computer.
cmake_options=(-DWITH_X11=OFF -DWITH_WAYLAND=OFF -DWITH_ALSA=OFF -DWITH_PULSE=OFF
  -DWITH_OSS=OFF -DWITH_SNDIO=OFF -DWITH_MACAUDIO=OFF -DWITH_CUPS=OFF -DWITH_FUSE=OFF
  -DWITH_KRB5=OFF -DWITH_PCSC=OFF -DWITH_PKCS11=OFF -DWITH_OPUS=OFF
  -DWITH_JSON_DISABLED=ON -DWITH_UNICODE_BUILTIN=ON -DCMAKE_INSTALL_SYSCONFDIR=/etc
  # A different compiler can thus link the libraries.
  -DCMAKE_INTERPROCEDURAL_OPTIMIZATION=OFF)

# Set the values for a Windows target, with clang-retro.
#   $1  the target in OpenSSL
#   $2  the version of Windows, as a number
#   $3  the version of Windows, as FreeRDP writes it
#   $4  the target triple
#   $5  the name of the sysroot
use_windows() {
  local retro=${CLANG_RETRO_ROOT:-$HOME/.local/opt/clang-retro}
  cc="$retro/bin/clang --config=$retro/bin/$target.cfg"
  ar=$retro/bin/llvm-ar ranlib=$retro/bin/llvm-ranlib
  export RC=$retro/bin/llvm-windres CLANG_RETRO_TARGET=$target
  ssl_target=$1 ssl_dir=C:/Windows/OpenSSL
  ssl_options+=("-D_WIN32_WINNT=$2")
  cmake_options=("-DCMAKE_TOOLCHAIN_FILE=$here/../../cmake/clang-retro.cmake"
    "-DCLANG_RETRO_TARGET=$target"
    "-DCLANG_RETRO_FLAGS=-I$here/compat -include $here/compat/old_crt.h"
    "-DCMAKE_WINDOWS_VERSION=$3"
    "-DCMAKE_RC_FLAGS=--target=$4 -I$here/compat -I$retro/sysroots/$5/include"
    -DWITH_NATIVE_SSPI=ON -DWITH_SIMD=OFF)
}

# Set the values for macOS 11 and later.
#   $1  the processor, as Apple writes it
use_macos() {
  cc="$(xcrun -f clang) -isysroot $(xcrun --show-sdk-path) -arch $1 -mmacosx-version-min=11.0"
  ssl_target=darwin64-$1-cc
  cmake_options+=("-DCMAKE_OSX_ARCHITECTURES=$1" -DCMAKE_OSX_DEPLOYMENT_TARGET=11.0
    "-DCMAKE_SYSTEM_PROCESSOR=$1")
}

case $target in
  winxp) use_windows mingw 0x0501 WINXP i586-pc-windows5.1-gnu win2k-xp ;;
  win7-x64) use_windows mingw64 0x0601 WIN7 x86_64-pc-windows6.1-gnu win-vista-x64 ;;
  macos11-*) use_macos "${target#*-}" ;;
  linux) cc=${CC:-cc} ssl_target=linux-$(uname -m) ;;
  *) echo "error: no support for $target" >&2; exit 2 ;;
esac

# Get one commit of a repository.
#   $1  the name of the directory
#   $2  the address
#   $3  the commit
fetch() {
  [ ! -d "$work/$1" ] || return 0
  git init -q "$work/$1"
  git -C "$work/$1" fetch -q --depth 1 "$2" "$3"
  git -C "$work/$1" checkout -q FETCH_HEAD
}
fetch zlib https://github.com/madler/zlib.git 99623ef7097352da7993ba614161fd6a311e046e # v1.4
fetch openssl https://github.com/openssl/openssl.git 938b2b47eb2a7c2d12fd0f23aa14b560249883ca # 3.5.10
fetch freerdp https://github.com/FreeRDP/FreeRDP.git 99feb58123c83346e5135378928383dd556ade0b # 3.35.1
if [[ $target == win* ]] && git -C "$work/freerdp" diff --quiet; then
  git -C "$work/freerdp" apply "$here/old-windows.patch"
fi

jobs=$(getconf _NPROCESSORS_ONLN)

echo "== zlib"
objects=()
for name in adler32 compress crc32 deflate inffast inflate inftrees trees zutil; do
  $cc -O2 -fPIC -c "$work/zlib/$name.c" -o "$work/$name.o"
  objects+=("$work/$name.o")
done
mkdir -p "$prefix/lib" "$prefix/include"
rm -f "$prefix/lib/libz.a"
"$ar" rcs "$prefix/lib/libz.a" "${objects[@]}"
cp "$work/zlib/zlib.h" "$work/zlib/zconf.h" "$prefix/include"

# OpenSSL must not load a library or a configuration from the directory of this
# build. On the computer of a user, a different user could make that directory.
echo "== OpenSSL"
if [ ! -f "$prefix/lib/libssl.a" ]; then
  mkdir -p "$work/openssl-build"
  (
    cd "$work/openssl-build"
    CC=$cc AR=$ar RANLIB=$ranlib \
      ../openssl/Configure "$ssl_target" "${ssl_options[@]}" \
      "--prefix=$prefix" --libdir=lib >configure.log
    make "-j$jobs" build_libs "OPENSSLDIR=$ssl_dir" >build.log 2>&1 ||
      { tail -n 40 build.log; exit 1; }
    make install_dev >install.log 2>&1 || { tail -n 40 install.log; exit 1; }
  )
fi

echo "== FreeRDP"
cmake -S "$work/freerdp" -B "$work/freerdp-build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
  "-DCMAKE_INSTALL_PREFIX=$prefix" -DCMAKE_INSTALL_LIBDIR=lib -DBUILD_SHARED_LIBS=OFF \
  "${cmake_options[@]}" \
  "-DCMAKE_PREFIX_PATH=$prefix" "-DOPENSSL_ROOT_DIR=$prefix" -DOPENSSL_USE_STATIC_LIBS=ON \
  "-DOPENSSL_INCLUDE_DIR=$prefix/include" \
  "-DLIB_EAY=$prefix/lib/libcrypto.a" "-DSSL_EAY=$prefix/lib/libssl.a" \
  "-DOPENSSL_CRYPTO_LIBRARY=$prefix/lib/libcrypto.a" \
  "-DOPENSSL_SSL_LIBRARY=$prefix/lib/libssl.a" \
  "-DZLIB_LIBRARY=$prefix/lib/libz.a" "-DZLIB_INCLUDE_DIR=$prefix/include" \
  -DWITH_SERVER=OFF -DWITH_CLIENT=OFF -DWITH_CLIENT_SDL=OFF -DWITH_SAMPLE=OFF \
  -DWITH_PLATFORM_SERVER=OFF -DWITH_SHADOW=OFF -DWITH_PROXY=OFF -DWITH_WINPR_TOOLS=OFF \
  -DWITH_FFMPEG=OFF -DWITH_SWSCALE=OFF -DWITH_MANPAGES=OFF -DWITH_CCACHE=OFF \
  -DCHANNEL_URBDRC=OFF -DCHANNEL_TSMF=OFF -DUSE_UNWIND=OFF \
  -DWITH_INTERNAL_RC4=ON -DWITH_INTERNAL_MD4=ON -DWITH_INTERNAL_MD5=ON \
  -DWITH_VERBOSE_WINPR_ASSERT=OFF >"$work/freerdp.log" 2>&1 ||
  { tail -n 40 "$work/freerdp.log"; exit 1; }
cmake --build "$work/freerdp-build" >"$work/freerdp-build.log" 2>&1 ||
  { grep -A8 "error" "$work/freerdp-build.log" | head -n 60; exit 1; }
cmake --install "$work/freerdp-build" >/dev/null
