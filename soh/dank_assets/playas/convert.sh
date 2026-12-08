#!/usr/bin/env bash
# Converts the play-as Young Link models in src/ (ModLoader64 zzplayas child .zobj files, unpacked from their .pak
# mods) into resources in out/objects/<object>/, then rebuilds Android/app/src/main/assets/dank.o2r. See README.md.
# Needs git, cmake, ninja, curl, python3 with Pillow.
#
#   soh/dank_assets/playas/convert.sh [work dir, default ~/playas-convert]
set -euo pipefail

WORK=${1:-$HOME/playas-convert}
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/../../.." && pwd)
MODELS="dank_playas_mmlink dank_playas_donald"
mkdir -p "$WORK"

# 1. ZAPD with the OTR exporter, as in ../mm/extract_mm.sh
ZAPD="$WORK/build-zapd/ZAPD/ZAPD.out"
if [ ! -x "$ZAPD" ]; then
    rm -rf "$WORK/src" && mkdir -p "$WORK/src"
    cp -r "$REPO/OTRExporter" "$REPO/ZAPDTR" "$REPO/libultraship" "$WORK/src/"
    mkdir -p "$WORK/src/soh/soh" && cp -r "$REPO/soh/soh/resource" "$WORK/src/soh/soh/"
    sed -i 's/^\(\s*\)continue$/\1continue;/' \
        "$WORK/src/libultraship/src/controller/controldevice/controller/mapping/sdl/SDLGyroMapping.cpp"
    cmake -S "$WORK/src/OTRExporter" -B "$WORK/build-zapd" -G Ninja -DCMAKE_BUILD_TYPE=Release
    curl -sSfL -o "$WORK/build-zapd/_deps/stb/stb_image.h" \
        https://raw.githubusercontent.com/nothings/stb/0bc88af4de5fb022db643c2d8e549a0927749354/stb_image.h
    ninja -C "$WORK/build-zapd" ZAPD
fi

# 2. Each model: an XML naming its pieces, ZAPD, and a second pass declaring the textures ZAPD couldn't size on
#    its own (it leaves those references empty: "texDecl == nullptr! PTR = 0x...").
#    gameplay_keep: a blank stand-in, only so ZAPD names the segment-4 textures the pieces use (their resources are
#    the game's own, in oot.o2r; the stand-in's output isn't kept).
RUN="$WORK/run"
KEEP_XML="$REPO/soh/assets/xml/N64_NTSC_10/objects/gameplay_keep.xml"
rm -rf "$RUN" && mkdir -p "$RUN/base" "$RUN/xml/objects"
head -c $((0x60000)) /dev/zero > "$RUN/base/gameplay_keep"
for m in $MODELS; do
    cp "$HERE/src/$m.zobj" "$RUN/base/$m"
    xml="$RUN/xml/objects/$m.xml"
    extra=""
    for pass in 1 2; do
        python3 -I "$HERE/make_playas_xml.py" "$HERE/src/$m.zobj" "$m" "$xml" "$KEEP_XML" $extra
        rm -rf "$RUN/Extract/objects/$m"
        (cd "$RUN" && "$ZAPD" e -i "$xml" -b base -o out -osf out -gsf 1 -se OTR > "zapd_$m.log" 2>&1)
        extra=$(grep -o 'texDecl == nullptr! PTR = 0x[0-9A-F]*' "$RUN/zapd_$m.log" | sed 's/.*0x//' | sort -u || true)
        [ -z "$extra" ] && break
        [ "$pass" = 2 ] && { echo "$m: textures still unresolved: $extra" >&2; exit 1; }
    done
    if grep -q 'error' "$RUN/zapd_$m.log"; then cat "$RUN/zapd_$m.log" >&2; exit 1; fi
done
rm -rf "$HERE/out/objects" && mkdir -p "$HERE/out/objects"
for m in $MODELS; do cp -r "$RUN/Extract/objects/$m" "$HERE/out/objects/"; done

# 3. dank.o2r, and a check that the pieces the game code asks for are there
python3 -I "$REPO/soh/dank_assets/make_dank_o2r.py" "$REPO/Android/app/src/main/assets/dank.o2r"
python3 -I "$REPO/soh/dank_assets/check_dank_o2r.py" "$REPO/Android/app/src/main/assets/dank.o2r" \
    objects/dank_playas_mmlink/gPlayas_HEAD objects/dank_playas_mmlink/gPlayas_LFIST_SWORD \
    objects/dank_playas_mmlink/gPlayasEye0Tex objects/dank_playas_mmlink/gPlayasMouth0Tex \
    objects/dank_playas_donald/gPlayas_HEAD objects/dank_playas_donald/gPlayas_LFIST_SWORD
