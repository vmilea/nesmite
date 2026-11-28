#!/bin/sh
# Compiles the CRT's shaders into src/platform/pc/sdl/crt_shaders.hpp, kept in the repository so that
# builds need no shader tools. Run it after changing a shader. Needs glslc (the Vulkan SDK or shaderc).
#
# Usage: scripts/build_shaders.sh
case "$1" in -h | --help) sed -n '2,/^[^#]/s/^# \{0,1\}//p' "$0"; exit 0 ;; esac
set -e
root="$(cd "$(dirname "$0")/.." && pwd)"
shaders="$root/src/platform/pc/sdl/shaders"
out="$root/src/platform/pc/sdl/crt_shaders.hpp"
scratch="$(mktemp -d)"
trap 'rm -rf "$scratch"' EXIT

{
    printf '#pragma once\n\n// Written by scripts/build_shaders.sh, from src/platform/pc/sdl/shaders/\n\n'
    printf '// clang-format off\n#include <base/common.hpp>\n\nnamespace mite {\n'
    for name in crt_beam crt_face; do
        glslc -O -fshader-stage=frag "$shaders/$name.frag" -o "$scratch/$name.spv"
        upper="$(printf '%s' "$name" | tr '[:lower:]' '[:upper:]')"
        printf '\nalignas(4) static constexpr u8 %s_SPIRV[] = {\n' "$upper"
        od -An -v -tx1 -w16 "$scratch/$name.spv" | sed -E 's/ ([0-9a-f]{2})/0x\1, /g; s/ $//; s/^/    /'
        printf '};\n'
    done
    printf '\n} // namespace mite\n// clang-format on\n'
} > "$out"
