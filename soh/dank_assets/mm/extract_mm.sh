#!/usr/bin/env bash
# Converts the Majora's Mask assets the mod uses (Happy Mask Salesman, Romani's / Postman's / Kafei's Masks, the
# Hero's Shield, their menu icons and names) into soh/dank_assets/mm/out/, then rebuilds Android/app/src/main/assets/dank.o2r.
# See README.md. Needs: git, cmake, ninja, python3, and the Majora's Mask N64 US ROM.
#
#   soh/dank_assets/mm/extract_mm.sh /path/to/mm.us.z64 [work dir, default ~/mm-extract]
set -euo pipefail

ROM=${1:?usage: extract_mm.sh <mm.us.z64> [work dir]}
WORK=${2:-$HOME/mm-extract}
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/../../.." && pwd)
MM_SHA1=d6133ace5afaa0882cf214cf88daba39e266c078
MM_COMMIT=c632c7afa7c1501e44cff42e5f45f8ef14d40b69 # zeldaret/mm
OBJECTS="object_osn object_mask_romerny object_mask_posthat object_mask_kerfay"
# Objects whose Majora's Mask names Ocarina of Time uses for its own: converted from renamed copies.
RENAMED="object_mm_link_child=object_link_child object_mm_gi_shield_2=object_gi_shield_2"

echo "$MM_SHA1  $ROM" | sha1sum -c --quiet || { echo "not the Majora's Mask N64 US ROM" >&2; exit 1; }
mkdir -p "$WORK"

# 1. zeldaret/mm (tools only), its Python packages, and the split ROM
if [ ! -d "$WORK/mm" ]; then
    git clone -q --filter=blob:none https://github.com/zeldaret/mm.git "$WORK/mm"
fi
git -C "$WORK/mm" checkout -q "$MM_COMMIT"
[ -x "$WORK/venv/bin/python" ] || python3 -m venv "$WORK/venv"
"$WORK/venv/bin/pip" install -q crunch64 ipl3checksum pyyaml colorama pillow
PY="$WORK/venv/bin/python"
(
    cd "$WORK/mm"
    cp "$ROM" baseroms/n64-us/baserom.z64
    "$PY" tools/decompress_baserom.py -v n64-us
    "$PY" tools/extract_baserom.py baseroms/n64-us/baserom-decompressed.z64 extracted/n64-us/baserom -v n64-us
    "$PY" tools/extract_yars.py -v n64-us extracted/n64-us/baserom
)
BASEROM="$WORK/mm/extracted/n64-us/baserom"

# 2. ZAPD with the OTR exporter, built for this machine from the repo's own submodules.
#    Two fixes only needed off Android: a missing ';' in libultraship's SDLGyroMapping.cpp (applied to a copy of
#    the tree, never to the submodule), and stb_image.h, which CMake's download step can't fetch through a proxy.
if [ ! -x "$WORK/build-zapd/ZAPD/ZAPD.out" ]; then
    rm -rf "$WORK/src" && mkdir -p "$WORK/src"
    cp -r "$REPO/OTRExporter" "$REPO/ZAPDTR" "$REPO/libultraship" "$WORK/src/"
    mkdir -p "$WORK/src/soh/soh" && cp -r "$REPO/soh/soh/resource" "$WORK/src/soh/soh/" # the exporter's resource types
    sed -i 's/^\(\s*\)continue$/\1continue;/' \
        "$WORK/src/libultraship/src/controller/controldevice/controller/mapping/sdl/SDLGyroMapping.cpp"
    cmake -S "$WORK/src/OTRExporter" -B "$WORK/build-zapd" -G Ninja -DCMAKE_BUILD_TYPE=Release
    curl -sSfL -o "$WORK/build-zapd/_deps/stb/stb_image.h" \
        https://raw.githubusercontent.com/nothings/stb/0bc88af4de5fb022db643c2d8e549a0927749354/stb_image.h
    ninja -C "$WORK/build-zapd" ZAPD
fi

# 3. The objects, as resources. The XMLs sit in an objects/ folder so the exporter names (and hashes) every
#    reference "objects/<object>/<symbol>", the same path the resource has in dank.o2r.
RUN="$WORK/zapd-run"
rm -rf "$RUN" && mkdir -p "$RUN"
for f in $OBJECTS; do
    (cd "$RUN" && "$WORK/build-zapd/ZAPD/ZAPD.out" e -i "$HERE/xml/objects/$f.xml" -b "$BASEROM" \
        -o out -osf out -gsf 1 -se OTR > "zapd_$f.log")
done
mkdir -p "$RUN/renamed"
for pair in $RENAMED; do
    f=${pair%%=*}
    cp "$BASEROM/${pair#*=}" "$RUN/renamed/$f"
    (cd "$RUN" && "$WORK/build-zapd/ZAPD/ZAPD.out" e -i "$HERE/xml/objects/$f.xml" -b renamed \
        -o out -osf out -gsf 1 -se OTR > "zapd_$f.log")
    if grep -q error "$RUN/zapd_$f.log"; then cat "$RUN/zapd_$f.log" >&2; exit 1; fi
done
rm -rf "$HERE/out/objects" && mkdir -p "$HERE/out/objects"
cp -r "$RUN/Extract/objects/." "$HERE/out/objects/"

# 4. Menu icons and names
"$PY" -I "$HERE/extract_icons.py" "$BASEROM" "$HERE/out/textures"

# 4b. His voice: NA_SE_VO_OMVO00-06 are sound-font 0 effects 445-451 (seq_0's CHAN_VO_CHVO07 / CHAN_VO_OMVO03
#     channels: effect = sfx index - channel base + 64 x layer transpose), samples 366-372 of sample bank 0.
#     zeldaret/mm's audio extraction writes them as 16 kHz mono .wav.
(
    cd "$WORK/mm"
    make -s -C tools/audio/sampleconv
    "$PY" tools/extract_audio.py -b extracted/n64-us/baserom -o extracted/n64-us -v n64-us --read-xml > "$WORK/audio.log"
)
rm -rf "$HERE/out/audio" && mkdir -p "$HERE/out/audio"
for i in 0 1 2 3 4 5 6; do
    cp "$WORK/mm/extracted/n64-us/assets/audio/samples/SampleBank_0/Sample$((366 + i)).half.wav" \
        "$HERE/out/audio/salesman_omvo0$i.wav"
done

# 5. dank.o2r, and a check that what the game code uses is there
"$PY" -I "$REPO/soh/dank_assets/make_dank_o2r.py" "$REPO/Android/app/src/main/assets/dank.o2r"
python3 "$REPO/soh/dank_assets/check_dank_o2r.py" "$REPO/Android/app/src/main/assets/dank.o2r" \
    objects/object_osn/gHappyMaskSalesmanSkel objects/object_osn/gHappyMaskSalesmanIdleAnim \
    objects/object_mask_romerny/object_mask_romerny_DL_0007A0 objects/object_mask_posthat/object_mask_posthat_DL_000290 \
    objects/object_mask_kerfay/gKafeisMaskDL textures/dank_mod/gRomaniMaskIconTex textures/dank_mod/gPostmansMaskIconTex \
    textures/dank_mod/gKafeisMaskIconTex textures/dank_mod/gRomaniMaskItemNameENGTex \
    objects/object_mm_link_child/gLinkHumanHerosShieldDL objects/object_mm_link_child/gLinkHumanHerosShieldWithMtxDL \
    objects/object_mm_gi_shield_2/gGiHerosShieldDL objects/object_mm_gi_shield_2/gGiHerosShieldEmblemDL \
    textures/dank_mod/gHerosShieldIconTex textures/dank_mod/gHerosShieldItemNameENGTex \
    textures/dank_mod/gPostmansMaskItemNameENGTex textures/dank_mod/gKafeisMaskItemNameENGTex
