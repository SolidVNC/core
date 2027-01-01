#!/bin/sh
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Build the linker ld64 and its tools for Mac OS X 10.4 (PowerPC and Intel) on
# Linux. The linker of clang-retro cannot make these programs. The sources are
# the cctools-port of T. Poechtrager, with the patch and the script of
# clang-retro.
#
# usage: cmake/build-cctools.sh DIRECTORY
#
#   DIRECTORY  The place for the tools. Give it to old-mac.cmake as
#              SOLIDVNC_CCTOOLS.
#
# This needs git, clang, make, automake, autoconf, libtool, uuid-dev and
# libssl-dev.
set -eu

revision=f9770a35b670e64883286305d08caac9d46e126f
mkdir -p "$1"
PREFIX=$(cd "$1" && pwd)
export PREFIX

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
git init -q dos-sdk
git -C dos-sdk fetch -q --depth 1 https://github.com/clang-retro/dos-sdk.git "$revision"
git -C dos-sdk checkout -q FETCH_HEAD
sh dos-sdk/scripts/build-cctools-ppc.sh
