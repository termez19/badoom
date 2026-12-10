#!/bin/sh
# Usage: sh tools/configure.sh [Release|Debug] [build dir] [extra cmake args...]
# Optional: BADOOM_DEPS_DIR points at a folder with ready sources, so nothing is downloaded:
#   $BADOOM_DEPS_DIR/build/_deps/juce-src
#   $BADOOM_DEPS_DIR/build/_deps/clap_juce_extensions-src
#   $BADOOM_DEPS_DIR/.cache/catch2-src
# Unset variable or a missing folder: that dependency is downloaded by CMake (FetchContent).
set -e
BT="${1:-Release}"
DIR="${2:-build}"
[ $# -ge 2 ] && shift 2 || shift $#
set -- -S . -B "$DIR" -G Ninja -DCMAKE_BUILD_TYPE="$BT" "$@"
if [ -n "${BADOOM_DEPS_DIR:-}" ]; then
  [ -d "$BADOOM_DEPS_DIR/build/_deps/juce-src" ] &&
    set -- "$@" "-DFETCHCONTENT_SOURCE_DIR_JUCE=$BADOOM_DEPS_DIR/build/_deps/juce-src"
  [ -d "$BADOOM_DEPS_DIR/build/_deps/clap_juce_extensions-src" ] &&
    set -- "$@" "-DFETCHCONTENT_SOURCE_DIR_CLAP_JUCE_EXTENSIONS=$BADOOM_DEPS_DIR/build/_deps/clap_juce_extensions-src"
  [ -d "$BADOOM_DEPS_DIR/.cache/catch2-src" ] &&
    set -- "$@" "-DFETCHCONTENT_SOURCE_DIR_CATCH2=$BADOOM_DEPS_DIR/.cache/catch2-src"
fi
cmake "$@"
