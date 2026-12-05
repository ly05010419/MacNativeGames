#!/bin/zsh
# Build the NSP/XCI extractor (runtime/tools/nx_extract) ahead of time with .NET NativeAOT into one arm64 program
# that needs no .NET runtime, so a released Launcher can extract the game without the .NET SDK, without a .NET
# runtime and without the LibHac package (tools/deps/offline.py NOT_CARRIED).
# The extraction uses the copy in games/hwde/prebuilt/macos-arm64 (made with this script). This is a DEVELOPMENT
# tool: run it only after changing the extractor's sources, never as a fallback for a player. It needs the .NET 10
# SDK and, the first time, network access (the NativeAOT compiler packages from NuGet).
# LibHac 0.19.0 comes from $HWDE_LIBHAC if set, else it is downloaded from NuGet; either way its SHA-256 is checked
# against the pin in tools/deps/pins.py, and the build takes LibHac from nowhere else.
# Nothing is written inside the checkout except the two files below.
# usage: games/hwde/tools/nx_extract/publish_native.sh [dotnet]
#        -> games/hwde/prebuilt/macos-arm64/nx_extract and its line in that folder's SHA256SUMS
set -e
HERE=${0:A:h}
REPO=${HERE:h:h:h:h}
SRC=$REPO/games/hwde/runtime/tools/nx_extract
OUT=$REPO/games/hwde/prebuilt/macos-arm64
DOTNET=${1:-dotnet}
LIBHAC_SHA256=1431267861db5ff68216315b164f10c0edab4df162cedf5429bf8a143b76de19
LIBHAC_URL=https://api.nuget.org/v3-flatcontainer/libhac/0.19.0/libhac.0.19.0.nupkg

WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT INT TERM HUP
mkdir -p "$WORK/feed" "$WORK/proj" "$WORK/nuget" "$WORK/cli" "$WORK/tmp"

# LibHac 0.19.0, verified against the pin before it can be restored from
PKG=$WORK/feed/libhac.0.19.0.nupkg
if [[ -n $HWDE_LIBHAC ]]; then cp "${~HWDE_LIBHAC}" "$PKG"; else curl -fsSL -o "$PKG" "$LIBHAC_URL"; fi
GOT=$(shasum -a 256 "$PKG" | awk '{print $1}')
[[ $GOT == $LIBHAC_SHA256 ]] || { echo "LibHac 0.19.0 SHA-256 mismatch: $GOT (want $LIBHAC_SHA256)"; exit 1; }

# Build from a copy outside the checkout: restore and publish write obj/ and bin/ beside the project.
cp "$SRC/Program.cs" "$SRC/nx_extract.csproj" "$WORK/proj/"
# The extractor's own NuGet.Config clears every feed on purpose, so a player's build can never reach the network.
# This development build needs NuGet for the NativeAOT compiler, and takes LibHac only from the verified feed above.
cat > "$WORK/proj/NuGet.Config" <<'EOF'
<?xml version="1.0" encoding="utf-8"?>
<configuration>
  <packageSources>
    <clear />
    <add key="verified-libhac" value="../feed" />
    <add key="nuget.org" value="https://api.nuget.org/v3/index.json" />
  </packageSources>
  <fallbackPackageFolders><clear /></fallbackPackageFolders>
  <packageSourceMapping>
    <clear />
    <packageSource key="verified-libhac"><package pattern="LibHac" /></packageSource>
    <packageSource key="nuget.org"><package pattern="*" /></packageSource>
  </packageSourceMapping>
</configuration>
EOF

# A private package cache, so the verified LibHac cannot be shadowed by whatever is in the Mac's global one
export NUGET_PACKAGES=$WORK/nuget DOTNET_CLI_HOME=$WORK/cli TMPDIR=$WORK/tmp
"$DOTNET" publish "$WORK/proj/nx_extract.csproj" -c Release -r osx-arm64 \
  -p:PublishAot=true -p:InvariantGlobalization=true -o "$WORK/out"

[[ -f $WORK/out/nx_extract ]] || { echo "the publish wrote no nx_extract"; exit 1; }
if otool -L "$WORK/out/nx_extract" | grep -qiE 'dotnet|libcoreclr|libhostfxr'; then
  echo "the program still links a .NET installation:"; otool -L "$WORK/out/nx_extract"; exit 1
fi

mkdir -p "$OUT"
cp "$WORK/out/nx_extract" "$OUT/nx_extract"
chmod 755 "$OUT/nx_extract"
# Replace this program's line in SHA256SUMS and leave every other line as it is
LINE=$(cd "$OUT" && shasum -a 256 nx_extract)
{ grep -v '  nx_extract$' "$OUT/SHA256SUMS" 2>/dev/null || true; print -r -- "$LINE" } | sort -k2 > "$WORK/sums"
mv "$WORK/sums" "$OUT/SHA256SUMS"
echo "built $OUT/nx_extract ($(stat -f %z "$OUT/nx_extract") bytes)"
echo "$LINE"
"$DOTNET" --version | sed 's/^/.NET SDK /'
