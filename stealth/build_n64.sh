#!/bin/bash
# Perfect Dark Stealth for the N64, built on Linux or WSL from your own ROM:
#   bash stealth/build_n64.sh BASEROM.z64 OUT.z64
#
# The original decompilation (the commit the PC port branched from, in this
# repo's history) + n64.patch + hooks.py + src/game/stealth.c, shared with the
# PC version; compiled with gcc. The source tree (1.3 GB) lives in $PD_N64_WORK
# (default ~/pd-n64, shared with the randomizer's build). linux.sh runs this and
# lists the packages to install.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/.." && pwd)
ROM=$1
OUT=$2
WORK=${PD_N64_WORK:-$HOME/pd-n64}
SRC=$WORK/src
UPSTREAM=0235a971d6fb1a0d4421856d5a65aa8067bd4658

if [ -z "$OUT" ] || [ "$(md5sum < "$ROM" | cut -c1-32)" != e03b088b6ac9e0080440efed07c1e40f ]; then
    echo "usage: build_n64.sh BASEROM.z64 OUT.z64   (BASEROM: Perfect Dark US V1.1, .z64)"; exit 1
fi
ROM=$(realpath "$ROM"); OUT=$(realpath -m "$OUT")
mkdir -p "$WORK" "$(dirname "$OUT")"

if ! command -v armips > /dev/null; then
    if [ ! -x "$WORK/bin/armips" ]; then
        echo "building armips (once)..."
        [ -d "$WORK/armips" ] || git clone -q --recursive --depth 1 -b v0.11.0 https://github.com/Kingcom/armips.git "$WORK/armips"
        { cmake -S "$WORK/armips" -B "$WORK/armips/build" -DCMAKE_BUILD_TYPE=Release -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
            && make -C "$WORK/armips/build"; } > "$WORK/armips.log" 2>&1 || { tail -5 "$WORK/armips.log"; exit 1; }
        mkdir -p "$WORK/bin"; cp "$WORK/armips/build/armips" "$WORK/bin/"
    fi
    export PATH="$WORK/bin:$PATH"
fi

if [ ! -d "$SRC/.git" ]; then
    git -C "$REPO" cat-file -e "$UPSTREAM" 2> /dev/null || { echo "this needs the whole repo: clone it without --depth"; exit 1; }
    echo "getting the decompilation (once)..."
    git clone -q --no-checkout -c core.autocrlf=false "$REPO" "$SRC"
fi
cd "$SRC"
git checkout -q -f "$UPSTREAM"
if [ ! -f .rando-assets-extracted ]; then       # the randomizer's name for it
    echo "extracting the assets from the ROM (once)..."
    cp "$ROM" pd.ntsc-final.z64
    make extract ROMID=ntsc-final > "$WORK/extract.log" 2>&1 || { tail -5 "$WORK/extract.log"; exit 1; }
    touch .rando-assets-extracted
fi

tr -d '\r' < "$HERE/n64.patch" | git apply
python3 "$HERE/hooks.py" . --n64
tr -d '\r' < "$REPO/src/game/stealth.c" > src/game/stealth.c
tr -d '\r' < "$REPO/src/include/game/stealth.h" > src/include/game/stealth.h

echo "compiling (a few minutes the first time)..."
make -j"${JOBS:-$(nproc)}" ROMID=ntsc-final MATCHING=0 COMPILER=gcc EXTRA_DEFS="$EXTRA_DEFS" > "$WORK/build.log" 2>&1 \
    || { grep -E "error:|undefined reference|too big|\*\*\*" "$WORK/build.log" | head -20; FAILED=1; }
[ -n "$FAILED" ] || cp build/ntsc-final/pd.z64 "$OUT"
rm -f src/game/stealth.c src/include/game/stealth.h
git checkout -q -f "$UPSTREAM"
[ -z "$FAILED" ]

# Flash carts know the save type (16K EEPROM) from Perfect Dark's own game ID, so
# it stays. EMULATOR=1: the "ED" header Mupen64Plus-based emulators need instead
# (not every flash cart knows that one: no save chip, so no Game Pak in the menus).
python3 - "$OUT" "$EMULATOR" <<'PY'
import sys
with open(sys.argv[1], "r+b") as f:
    head = f.read(0x40)
    if head[:4] != b"\x80\x37\x12\x40" or head[0x3B:0x40] != b"NPDE\x01":
        sys.exit("the build didn't make a Perfect Dark ROM")
    if sys.argv[2]:
        f.seek(0x3C)
        f.write(b"EDE\x20")
PY
echo "$OUT"
