#!/bin/zsh
# Build the shader translator this game's build runs (dmsh_xlate: original Switch shaders -> SPIR-V), compiled ahead
# of time with NativeAOT into one arm64 program that needs no .NET runtime -- as games/xc3 builds its own translator.
# Why: the released Launcher carries no .NET SDK and no .NET runtime (tools/deps/offline.py NOT_CARRIED), and the
# translator this game shipped until now is framework-dependent: 12 files that only run on an installation of .NET.
#
# The source is NOT in this repository, deliberately (prebuilt/macos-arm64/README.md): it is nxnative's, at the commit
# third_party/nxnative/import-manifest.json pins, together with that tree's own Ryujinx subset -- which is NOT the
# pristine 1.3.2 in vendor/ryujinx (12 files differ: the AOFFI offsets, the bindless handle through a phi, and the 1D
# texel fetch, each documented in nxnative's own README). Building from vendor/ryujinx would make a DIFFERENT
# translator, so this script uses the pinned tree's. NXNATIVE_SRC=<checkout that HAS that commit> uses a local one
# instead -- and is verified like the fetched one: the two source files' fingerprint only covers the two source files,
# while the translating itself is the 363 files of that Ryujinx subset. Both subtrees are therefore compared against
# the pinned commit and any local change, a new file included, is refused. Without that check NXNATIVE_SRC could hold
# any Ryujinx tree (vendor/ryujinx among them) and still pass with the right --source-sha: a different translator,
# correctly signed.
#
# One line of that source has to change for NativeAOT, and the change is declared here, not upstream: patches/*.patch
# (measured on 2026-12-04 -- the pinned source writes the fetch1d reflection with JsonArray.Add<T> of an int, which
# under NativeAOT has no JsonTypeInfo for System.Int32 and throws, so 20 of 61 jobs wrote no .res.json while all 71
# SPIR-V came out byte-identical). The patch is applied to a COPY: the checkout stays at the pin, and the sources are
# verified against the pin BEFORE it is applied, with --check first so a patch that does not match exactly is refused.
# The program's provenance is therefore two things, both verified here and both printed: the commit and the patch.
#
# What makes the result's provenance checkable:
# dmsh_xlate embeds its two source files and prints their SHA-256 for --source-sha (its csproj says so), and
# dmsh_chain.lock records that value as xlate_source. So this script hashes the fetched sources BEFORE building and
# refuses unless they are the sources the lock names, and checks the built program prints the same. NativeAOT is asked
# for on the command line, never by editing the csproj: that file is one of the two the fingerprint covers.
#
# This is a development tool. No build of the game runs it (it runs the binary), so a player needs no .NET for it:
# tests/test_offline_store.py declares it in NOT_FETCHED and SDK_NOT_IN_A_BUILD. Run it only when the pin moves.
# Needs the .NET 10 SDK and, the first time, network access (NuGet packages and the NativeAOT compiler).
# usage: games/hwde/tools/dmsh_xlate/publish_native.sh [dotnet] [output-dir]
#        default output: games/hwde/prebuilt/macos-arm64/dmsh_xlate_native/dmsh_xlate (+ .sha256)
set -e
HERE=${0:A:h}
GAME=${HERE:h:h}
REPO=${GAME:h:h}
DOTNET=${1:-dotnet}
OUT=${2:-$GAME/prebuilt/macos-arm64/dmsh_xlate_native}
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT INT TERM HUP

# the pin, and the source fingerprint the chain records for it
COMMIT=$(sed -n 's/.*"commit": "\([0-9a-f]\{40\}\)".*/\1/p' "$GAME/third_party/nxnative/import-manifest.json")
[[ ${#COMMIT} == 40 ]] || { echo "no nxnative commit in third_party/nxnative/import-manifest.json"; exit 1; }
WANT=$(sed -n 's/^xlate_source[[:space:]]*\([0-9a-f]\{16\}\)$/\1/p' "$GAME/runtime/gfx/tools/dmsh_chain.lock")
[[ ${#WANT} == 16 ]] || { echo "no xlate_source in runtime/gfx/tools/dmsh_chain.lock"; exit 1; }

SRC=${NXNATIVE_SRC:-$WORK/nxnative}
if [[ -z $NXNATIVE_SRC ]]; then
  git init -q "$SRC"
  git -C "$SRC" config core.sparseCheckout true
  git -C "$SRC" sparse-checkout set --no-cone 'dm/gfx/tools/dmsh_xlate/*' 'dm/third_party/ryujinx/*'
  git -C "$SRC" fetch -q --depth 1 --filter=blob:none https://github.com/seedds/nxnative "$COMMIT"
  git -C "$SRC" checkout -q FETCH_HEAD
fi
XREL=dm/gfx/tools/dmsh_xlate
RREL=dm/third_party/ryujinx
XSRC=$SRC/$XREL
[[ -f $XSRC/Program.cs && -f $XSRC/dmsh_xlate.csproj ]] || { echo "$XSRC is not nxnative's dmsh_xlate source"; exit 1; }

# Every source that ends up compiled in must be the pinned commit's, not only the two the fingerprint covers.
# Compared against the commit itself, not against HEAD: a checkout may sit on any branch as long as its content for
# these two subtrees is the pin's. And -uall, so a NEW file dropped into the tree is refused like an edited one.
git -C "$SRC" cat-file -e "$COMMIT^{commit}" 2>/dev/null || {
  echo "$SRC does not have the pinned nxnative commit $COMMIT"; exit 1; }
DIRTY=$(git -C "$SRC" status --porcelain -uall -- "$XREL" "$RREL")
[[ -z $DIRTY ]] || { echo "local changes in the pinned sources:\n$DIRTY"; exit 1; }
git -C "$SRC" diff --quiet "$COMMIT" -- "$XREL" "$RREL" || {
  echo "the sources differ from the pinned commit $COMMIT:"
  git -C "$SRC" diff --stat "$COMMIT" -- "$XREL" "$RREL"; exit 1; }
NF=$(git -C "$SRC" ls-tree -r --name-only "$COMMIT" -- "$XREL" "$RREL" | wc -l | tr -d ' ')
echo "$NF files at nxnative $COMMIT, none changed: the translator's whole source"

# the pinned source, unpatched, is what the chain's current xlate_source names: check that before changing anything
BASE=$(cat "$XSRC/Program.cs" "$XSRC/dmsh_xlate.csproj" | shasum -a 256 | cut -c1-16)
[[ $BASE == $WANT ]] || { echo "the pinned source is not the one dmsh_chain.lock names: $BASE, wanted $WANT"; exit 1; }
echo "pinned source $BASE at nxnative $COMMIT: the fingerprint the chain records today"

# patch a copy, so the checkout stays at the pin; --check first, so a patch that no longer applies exactly is refused
BUILD=$WORK/src
mkdir -p "$BUILD/$XREL" "$BUILD/$RREL"
/usr/bin/tar -cf - -C "$SRC" "$XREL" "$RREL" | /usr/bin/tar -xf - -C "$BUILD"
PSUM=none
PATCHES=($HERE/patches/*.patch(N))   # zsh: (N) makes an empty match an empty array instead of an error
if (( $#PATCHES )); then
  for pt in $PATCHES; do
    git -C "$BUILD" apply --check -p1 "$pt" || { echo "patch does not apply exactly: $pt"; exit 1; }
    git -C "$BUILD" apply -p1 "$pt"
    echo "patch applied: ${pt:t}"
  done
  PSUM=$(cat $PATCHES | shasum -a 256 | cut -c1-16)
fi

# the provenance gate: these two files, in this order, are what --source-sha hashes (dmsh_xlate.csproj EmbeddedResource)
XBUILD=$BUILD/$XREL
GOT=$(cat "$XBUILD/Program.cs" "$XBUILD/dmsh_xlate.csproj" | shasum -a 256 | cut -c1-16)
echo "source compiled: $GOT  (nxnative $COMMIT + patches $PSUM)"

# NativeAOT, with the csproj untouched: both properties go on the command line
"$DOTNET" publish "$XBUILD/dmsh_xlate.csproj" -c Release -r osx-arm64 -p:PublishAot=true -p:InvariantGlobalization=true \
  -p:RyuSrc="$BUILD/$RREL" -o "$WORK/out"
BIN=$WORK/out/dmsh_xlate
[[ -x $BIN ]] || { echo "no program at $BIN"; exit 1; }

# it must need no .NET runtime, and it must still be the same source
LINKED=$(otool -L "$BIN" | tail -n +2 | awk '{print $1}' | grep -v '^/usr/lib/' | grep -v '^/System/Library/' || true)
[[ -z $LINKED ]] || { echo "links outside the system:\n$LINKED"; exit 1; }
SHA=$("$BIN" --source-sha)
[[ $SHA == $GOT ]] || { echo "the program reports source $SHA, not the sources compiled ($GOT)"; exit 1; }
[[ $SHA == $WANT ]] && echo "dmsh_chain.lock already names this source" \
                    || echo "note: dmsh_chain.lock still names $WANT: the chain step has to record $SHA (and V moves)"

mkdir -p "$OUT"
cp "$BIN" "$OUT/dmsh_xlate"
shasum -a 256 "$OUT/dmsh_xlate" | awk '{print $1}' > "$OUT/dmsh_xlate.sha256"
echo "wrote $OUT/dmsh_xlate  ($(stat -f %z "$OUT/dmsh_xlate") bytes, source $SHA, nxnative $COMMIT + patches $PSUM)"
