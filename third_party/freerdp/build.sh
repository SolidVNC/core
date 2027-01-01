#!/bin/bash
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Build FreeRDP, OpenSSL and zlib for Windows with clang-retro.
#
#   third_party/freerdp/build.sh TARGET PREFIX [WORK]
#
#   TARGET  winxp or win7-x64
#   PREFIX  the directory for the result, for CMAKE_PREFIX_PATH
#   WORK    the directory for the sources and the object files (default: a
#           temporary directory)
#
# The result has only static libraries. Needs git, make, perl, ninja and
# CMake. Refer to docs/building.md.
set -euo pipefail
target=${1:?usage: build.sh TARGET PREFIX [WORK]}
prefix=$(realpath -m "${2:?usage: build.sh TARGET PREFIX [WORK]}")
if [ -n "${3:-}" ]; then
  work=$(realpath -m "$3")
else
  work=$(mktemp -d)
  trap 'rm -rf "$work"' EXIT
fi
here=$(cd "$(dirname "$0")" && pwd)
retro=${CLANG_RETRO_ROOT:-$HOME/.local/opt/clang-retro}
mkdir -p "$work" "$prefix"

case $target in
  winxp) ssl_target=mingw version=0x0501 system=WINXP triple=i586-pc-windows5.1-gnu sysroot=win2k-xp ;;
  win7-x64) ssl_target=mingw64 version=0x0601 system=WIN7 triple=x86_64-pc-windows6.1-gnu sysroot=win-vista-x64 ;;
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
if git -C "$work/freerdp" diff --quiet; then
  git -C "$work/freerdp" apply "$here/old-windows.patch"
fi

# All of the CMake projects use the toolchain file.
export CLANG_RETRO_TARGET=$target
common=(-G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_INSTALL_PREFIX=$prefix"
  "-DCMAKE_TOOLCHAIN_FILE=$here/../../cmake/clang-retro.cmake" -DCLANG_RETRO_TARGET="$target"
  -DBUILD_SHARED_LIBS=OFF)

echo "== zlib"
objects=()
for name in adler32 compress crc32 deflate inffast inflate inftrees trees zutil; do
  "$retro/bin/clang" "--config=$retro/bin/$target.cfg" -O2 -c "$work/zlib/$name.c" -o "$work/$name.o"
  objects+=("$work/$name.o")
done
mkdir -p "$prefix/lib" "$prefix/include"
rm -f "$prefix/lib/libz.a"
"$retro/bin/llvm-ar" rcs "$prefix/lib/libz.a" "${objects[@]}"
cp "$work/zlib/zlib.h" "$work/zlib/zconf.h" "$prefix/include"

# OpenSSL must not load a library or a configuration from the directory of this
# build. On the computer of a user, a different user could make that directory.
echo "== OpenSSL"
if [ ! -f "$prefix/lib/libssl.a" ]; then
  mkdir -p "$work/openssl-build"
  (
    cd "$work/openssl-build"
    CC="$retro/bin/clang --config=$retro/bin/$target.cfg" AR=$retro/bin/llvm-ar \
      RANLIB=$retro/bin/llvm-ranlib RC=$retro/bin/llvm-windres \
      ../openssl/Configure $ssl_target no-shared no-tests no-apps no-module no-docs no-quic \
      no-legacy no-async no-dso no-engine no-autoload-config -D_WIN32_WINNT=$version "--prefix=$prefix" --libdir=lib >configure.log
    make -j"$(nproc)" build_libs OPENSSLDIR=C:/Windows/OpenSSL >build.log 2>&1 || { tail -n 40 build.log; exit 1; }
    make install_dev >install.log 2>&1 || { tail -n 40 install.log; exit 1; }
  )
fi

echo "== FreeRDP"
flags="-I$here/compat -include $here/compat/old_crt.h"
cmake -S "$work/freerdp" -B "$work/freerdp-build" "${common[@]}" \
  "-DCLANG_RETRO_FLAGS=$flags" -DCMAKE_WINDOWS_VERSION=$system \
  "-DCMAKE_RC_FLAGS=--target=$triple -I$here/compat -I$retro/sysroots/$sysroot/include" \
  "-DCMAKE_PREFIX_PATH=$prefix" "-DOPENSSL_ROOT_DIR=$prefix" -DOPENSSL_USE_STATIC_LIBS=ON \
  "-DOPENSSL_INCLUDE_DIR=$prefix/include" \
  "-DLIB_EAY=$prefix/lib/libcrypto.a" "-DSSL_EAY=$prefix/lib/libssl.a" \
  "-DOPENSSL_CRYPTO_LIBRARY=$prefix/lib/libcrypto.a" \
  "-DOPENSSL_SSL_LIBRARY=$prefix/lib/libssl.a" \
  "-DZLIB_LIBRARY=$prefix/lib/libz.a" "-DZLIB_INCLUDE_DIR=$prefix/include" \
  -DWITH_SERVER=OFF -DWITH_CLIENT=OFF -DWITH_CLIENT_SDL=OFF -DWITH_SAMPLE=OFF \
  -DWITH_PLATFORM_SERVER=OFF -DWITH_SHADOW=OFF -DWITH_PROXY=OFF -DWITH_WINPR_TOOLS=OFF \
  -DWITH_FFMPEG=OFF -DWITH_SWSCALE=OFF -DWITH_MANPAGES=OFF -DWITH_CCACHE=OFF \
  -DCHANNEL_URBDRC=OFF -DCHANNEL_TSMF=OFF -DUSE_UNWIND=OFF -DWITH_SIMD=OFF \
  -DWITH_INTERNAL_RC4=ON -DWITH_INTERNAL_MD4=ON -DWITH_INTERNAL_MD5=ON \
  -DWITH_NATIVE_SSPI=ON -DWITH_VERBOSE_WINPR_ASSERT=OFF >"$work/freerdp.log" 2>&1 ||
  { tail -n 40 "$work/freerdp.log"; exit 1; }
cmake --build "$work/freerdp-build" >"$work/freerdp-build.log" 2>&1 ||
  { grep -A8 "error" "$work/freerdp-build.log" | head -n 60; exit 1; }
cmake --install "$work/freerdp-build" >/dev/null
