#!/bin/zsh
# 可选：用本目录独立准备的 Ryujinx 源码生成 NativeAOT 翻译器候选。
# 普通构建只使用 prebuilt 中已固定 SHA-256 的二进制，不需要 .NET。
# 需要 .NET 10；首次还原 NuGet 包需要网络。不会读写其他游戏的目录。
# 用法：tools/totk_xlate/publish_native.sh [dotnet]
# 源码放在 games/dave/tooling/ryujinx；候选输出留在 build 中，验证后再决定是否更新 prebuilt。
set -eu
HERE=${0:A:h}
GAME=${HERE:h:h}
DOTNET=${1:-dotnet}
SOURCE="$GAME/tooling/ryujinx"
if [[ ! -f "$SOURCE/src/Ryujinx.Graphics.Shader/Ryujinx.Graphics.Shader.csproj" ]]; then
  print -u2 "请先将与复制来源一致的 Ryujinx 源码准备到 $SOURCE；参见 COPIES.md。"
  exit 1
fi
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT INT TERM HUP
mkdir -p "$WORK/ryujinx-src" "$WORK/xlate"
cp -R "$SOURCE/." "$WORK/ryujinx-src/"
find "$WORK/ryujinx-src/src" -maxdepth 2 \( -name obj -o -name bin \) -type d -exec rm -rf {} +
for p in "$HERE"/patches/*.patch; do patch -s -d "$WORK/ryujinx-src" -p1 --forward < "$p"; done
cp "$HERE"/*.cs "$HERE"/totk_xlate.csproj "$WORK/xlate/"
"$DOTNET" publish "$WORK/xlate/totk_xlate.csproj" -c Release -r osx-arm64 -p:PublishAot=true -p:InvariantGlobalization=true \
  -p:RyuSrc="$WORK/ryujinx-src" -o "$WORK/out"
mkdir -p "$GAME/build"
OUT=$(mktemp -d "$GAME/build/translator-candidate.XXXXXX")
cp "$WORK/out/totk_xlate" "$OUT/totk_xlate"
shasum -a 256 "$OUT/totk_xlate" > "$OUT/totk_xlate.sha256"
print "候选已生成：$OUT；未替换已验证的 prebuilt 翻译器。"
