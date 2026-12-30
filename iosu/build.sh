#!/bin/sh
# Builds iosu/5dualu.ipx and iosu/wake-test/5dualwk.ipx. Needs git and devkitARM ($DEVKITPRO/devkitARM).
# Stroopwafel's own plugin template and headers are downloaded, not copied here.
set -e
STROOPWAFEL_COMMIT=f25549d

here=$(cd "$(dirname "$0")" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
export DEVKITARM="${DEVKITARM:-$DEVKITPRO/devkitARM}"
export PATH="$DEVKITARM/bin:$PATH"

git clone --quiet "${STROOPWAFEL_SOURCE:-https://github.com/StroopwafelCFW/stroopwafel}" "$work/stroopwafel"
git -C "$work/stroopwafel" checkout --quiet "$STROOPWAFEL_COMMIT"
export STROOPWAFEL_ROOT="$work/stroopwafel"

# build <output> [line to put before main.c]
build() {
    rm -rf "$work/plugin"
    cp -r "$STROOPWAFEL_ROOT/wafel_plugin_example" "$work/plugin"
    { echo "$2"; cat "$here/source/main.c"; } > "$work/plugin/source/main.c"
    make -C "$work/plugin"
    mkdir -p "$(dirname "$1")"
    cp "$work/plugin/wafel_plugin_example.ipx" "$1"
}
build "$here/5dualu.ipx" ""
build "$here/wake-test/5dualwk.ipx" "#define WAKE_GAMEPADS"
