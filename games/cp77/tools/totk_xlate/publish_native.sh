#!/bin/zsh
# Usage: publish_native.sh /external/shader-work [dotnet]
set -e
HERE=${0:A:h}
[[ -n "$1" ]] || { echo 'An external workspace is required'; exit 2; }
# the build script is games/oot's; MNG_TRANSLATOR_GAME points it at this title's sources (patches 0001-0041)
MNG_TRANSLATOR_GAME=${HERE:h:h} exec python3 "$HERE/../../../oot/tools/build_shader_service.py" --work "$1" --dotnet "${2:-dotnet}"
