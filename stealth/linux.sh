#!/bin/bash
# Perfect Dark Stealth on Linux: the N64 ROM and the PC game, from your own ROM.
#   bash stealth/linux.sh ROM.z64 [n64|pc]      (default: both)
set -e
cd "$(dirname "$0")/.."
ROM=$1
WHAT=${2:-both}
DEST=data/pd.ntsc-final.z64

need() {    # command package...
    command -v "$1" > /dev/null || MISSING="$MISSING ${*:2}"
}
need python3 python3
need git git
need make build-essential
need gcc build-essential
need g++ build-essential
need cmake cmake
if [ "$WHAT" != pc ]; then
    need mips-linux-gnu-ld binutils-mips-linux-gnu
    need mips-linux-gnu-gcc gcc-mips-linux-gnu
fi
if [ "$WHAT" != n64 ]; then
    [ -e /usr/include/SDL2/SDL.h ] || MISSING="$MISSING libsdl2-dev"
    [ -e /usr/include/zlib.h ] || MISSING="$MISSING zlib1g-dev"
    [ -e /usr/include/GL/gl.h ] || MISSING="$MISSING libgl1-mesa-dev"
fi
if [ -n "$MISSING" ]; then
    echo "Install these first, then run this again:"
    echo "  sudo apt install$(echo "$MISSING" | tr ' ' '\n' | sort -u | tr '\n' ' ' | sed 's/^ */ /')"
    exit 1
fi
if [ ! -f "$ROM" ] || [ "$(md5sum < "$ROM" | cut -c1-32)" != e03b088b6ac9e0080440efed07c1e40f ]; then
    echo "usage: bash stealth/linux.sh ROM.z64 [n64|pc]   (ROM: Perfect Dark US V1.1, .z64)"; exit 1
fi
mkdir -p data
[ "$(realpath "$ROM")" = "$(realpath -m "$DEST")" ] || cp "$ROM" "$DEST"

if [ "$WHAT" != pc ]; then
    echo "N64: building"
    bash stealth/build_n64.sh "$DEST" "Perfect Dark Stealth.z64"
fi
if [ "$WHAT" != n64 ]; then
    echo "PC: building"
    { cmake -G "Unix Makefiles" -B build . && cmake --build build -j"$(nproc)"; } > data/build-pc.log 2>&1 \
        || { grep -i "error" data/build-pc.log | head -20; tail -5 data/build-pc.log; exit 1; }
fi

echo
[ "$WHAT" = pc ] || echo "N64 ROM:  $PWD/Perfect Dark Stealth.z64"
[ "$WHAT" = n64 ] || echo "PC game:  bash $PWD/stealth/play.sh"
