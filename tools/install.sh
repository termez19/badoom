#!/bin/sh
# Usage: sh tools/install.sh [--dry-run]
# Copies Badoom.vst3 and Badoom.clap (Release build) to ~/Library/Audio/Plug-Ins/{VST3,CLAP} and Badoom.app (Standalone)
# to /Applications, replacing old copies, each copy signed again ad hoc (codesign -s -). Override: BADOOM_PLUGINS_DIR, BADOOM_APPS_DIR.
# --dry-run only prints what it would do. Build first: cmake --build build --target Badoom_VST3 Badoom_CLAP Badoom_Standalone.
set -eu
cd "$(dirname "$0")/.."
dry=0
case "${1:-}" in
    "") ;;
    --dry-run) dry=1 ;;
    *) echo "usage: sh tools/install.sh [--dry-run]" >&2; exit 2 ;;
esac
SRC=build/Badoom_artefacts/Release
DEST="${BADOOM_PLUGINS_DIR:-$HOME/Library/Audio/Plug-Ins}"
APPS_DIR="${BADOOM_APPS_DIR:-/Applications}"

# install_one <source bundle> <destination folder>
install_one() {
    src="$1"; dir="$2"
    name=$(basename "$src")
    if [ ! -e "$src" ]; then
        echo "missing $src (build it first)" >&2
        return 1
    fi
    if [ "$dry" -eq 1 ]; then
        echo "would copy $src -> $dir/$name"
        return 0
    fi
    mkdir -p "$dir" || return 1
    # copy next to the target under a temp name, then swap: the old copy stays until the new one is complete
    tmp="${dir:?}/.$name.new.$$"
    rm -rf "$tmp" || return 1
    if ! cp -R "$src" "$tmp"; then
        rm -rf "$tmp"
        return 1
    fi
    # re-sign ad hoc: the build signs before the bundle is complete (icon, plist), so the resource seal is broken and
    # codesign --verify fails; a fresh signature of the copy makes it pass (and on other Macs after xattr -cr)
    if ! codesign --force --deep -s - "$tmp" >/dev/null 2>&1 || ! codesign --verify --deep --strict "$tmp"; then
        echo "cannot sign $tmp" >&2
        rm -rf "$tmp"
        return 1
    fi
    rm -rf "${dir:?}/$name" || { rm -rf "$tmp"; return 1; }
    mv "$tmp" "$dir/$name" || { rm -rf "$tmp"; return 1; }
    echo "installed $dir/$name"
}

rc=0
install_one "$SRC/VST3/Badoom.vst3" "$DEST/VST3" || rc=1
install_one "$SRC/CLAP/Badoom.clap" "$DEST/CLAP" || rc=1
# The app is optional: if it is not built, say so and keep the plugins result.
if [ -e "$SRC/Standalone/Badoom.app" ]; then
    install_one "$SRC/Standalone/Badoom.app" "$APPS_DIR" || rc=1
else
    echo "skip Standalone: $SRC/Standalone/Badoom.app not built (cmake --build build --target Badoom_Standalone)"
fi
exit $rc
