#!/bin/zsh
# Build the shader translation service the packaged app runs (totk_xlate --service): the Ryujinx shader translator
# (vendor/ryujinx) with this project's patches (those of patches/ its recipe names, below) and the service (Service.cs), compiled ahead of time
# with NativeAOT into one arm64 program that needs no .NET runtime.
# build_app.py uses the copy in games/totk/prebuilt/macos-arm64 (made with this script), so building the app needs no
# .NET at all; run this only after changing the translator, its patches or Service.cs. Needs the .NET 10 SDK and network
# access the first time (NuGet packages, the NativeAOT compiler).
# SPIRV-Cross (build_app.py SPIRV_CROSS: the pinned commit, its sources and flags) is compiled in as well
# (spirv_cross_inproc.cpp: its own main.cpp's compile_iteration), so the service needs no process per shader. The
# sources are fetched at that commit; SPIRV_CROSS_SRC=<checkout at that commit> uses a local one instead.
# Each translator is built with the patches its folder's totk_xlate.patches names, in that order (2026-12-11, user: "翻译器
# 能不能 每个游戏独立，这样 ns1的游戏 不用重新更新全部着色器重翻"): a fix one game needs goes into that game's translator only
# (build_app.py NS2 own_translator), and the other games' translators, and their players' shaders, stay as they are.
# usage: games/totk/tools/totk_xlate/publish_native.sh [dotnet] [prebuilt folder]
#   -> <prebuilt folder>/totk_xlate (+ .sha256), built with <prebuilt folder>/totk_xlate.patches; the folder defaults to
#      games/totk/prebuilt/macos-arm64 (Tears of the Kingdom, Breath of the Wild, Pokopia), e.g. games/totk2/prebuilt/macos-arm64
set -e
HERE=${0:A:h}
REPO=${HERE:h:h:h:h}
DOTNET=${1:-dotnet}
OUT=${${2:-$REPO/games/totk/prebuilt/macos-arm64}:A}
RECIPE=$OUT/totk_xlate.patches
[[ -f $RECIPE ]] || { echo "$RECIPE: missing (the patches this translator is built with, one file of $HERE/patches per line)"; exit 1; }
PATCHES=(${(f)"$(grep -v -e '^#' -e '^[[:space:]]*$' "$RECIPE")"})
for name in "${PATCHES[@]}"; do
  [[ -f $HERE/patches/$name ]] || { echo "$RECIPE names $name, which is not in $HERE/patches"; exit 1; }
done
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT INT TERM HUP
mkdir -p "$WORK/ryujinx-src" "$WORK/xlate"
cp -R "$REPO/vendor/ryujinx/." "$WORK/ryujinx-src/"
find "$WORK/ryujinx-src/src" -maxdepth 2 \( -name obj -o -name bin \) -type d -exec rm -rf {} +
for name in "${PATCHES[@]}"; do patch -s -d "$WORK/ryujinx-src" -p1 --forward < "$HERE/patches/$name"; done
echo "patches (${#PATCHES[@]}, $RECIPE): ${PATCHES[1]} .. ${PATCHES[-1]}"
cp "$HERE"/*.cs "$HERE"/totk_xlate.csproj "$WORK/xlate/"
# SPIRV-Cross: the commit, sources and flags build_app.py builds the spirv-cross program from
PIN=$(sed -n "s/^SPIRV_CROSS = ('\([^']*\)', '\([0-9a-f]*\)')$/\1 \2/p" "$REPO/build_app.py")
URL=${PIN% *}; COMMIT=${PIN#* }
[[ ${#COMMIT} == 40 ]] || { echo "no SPIRV_CROSS pin in build_app.py"; exit 1; }
SRC=${SPIRV_CROSS_SRC:-$WORK/spirv-cross-src}
if [[ -z $SPIRV_CROSS_SRC ]]; then
  git init -q "$SRC" && git -C "$SRC" fetch -q --depth 1 "$URL" "$COMMIT" && git -C "$SRC" checkout -q FETCH_HEAD
fi
[[ $(git -C "$SRC" rev-parse HEAD) == $COMMIT ]] || { echo "$SRC is not SPIRV-Cross $COMMIT"; exit 1; }
SOURCES=(${(f)"$(python3 -c "import ast,re,sys; t=open(sys.argv[1]).read(); print(chr(10).join(s for s in ast.literal_eval(re.search(r'^SPIRV_CROSS_SOURCES = (\(.*?\))$', t, re.M|re.S).group(1)) if s != 'main.cpp'))" "$REPO/build_app.py")"})
FLAGS=(${(f)"$(python3 -c "import ast,re,sys; t=open(sys.argv[1]).read(); print(chr(10).join(ast.literal_eval(re.search(r'^SPIRV_CROSS_FLAGS = (\(.*?\))$', t, re.M).group(1))))" "$REPO/build_app.py")"})
FLAGS+=(-mmacosx-version-min=12.0)   # as the NativeAOT link of the service (otherwise every object warns and may need a newer macOS)
mkdir -p "$WORK/spvc"
for f in "${SOURCES[@]}"; do xcrun clang++ "${FLAGS[@]}" -c "$SRC/$f" -o "$WORK/spvc/${f%.cpp}.o" & done
xcrun clang++ "${FLAGS[@]}" -I"$SRC" -c "$HERE/spirv_cross_inproc.cpp" -o "$WORK/spvc/spirv_cross_inproc.o" &   # includes main.cpp
wait
xcrun ar rcs "$WORK/libtotk_spirv_cross.a" "$WORK"/spvc/*.o
"$DOTNET" publish "$WORK/xlate/totk_xlate.csproj" -c Release -r osx-arm64 -p:PublishAot=true -p:InvariantGlobalization=true \
  -p:RyuSrc="$WORK/ryujinx-src" -p:TotkSpirvCrossLib="$WORK/libtotk_spirv_cross.a" -o "$WORK/out"
mkdir -p "$OUT"
rm -f "$OUT/totk_xlate"   # a new file, never one written over in place (macOS keeps the signature it checked for a file it ran)
cp "$WORK/out/totk_xlate" "$OUT/totk_xlate"
shasum -a 256 "$OUT/totk_xlate" | awk '{print $1}' > "$OUT/totk_xlate.sha256"
echo "built $OUT/totk_xlate (sha256 $(cat "$OUT/totk_xlate.sha256"))"
