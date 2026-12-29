#!/bin/bash
# What the program would still lack if it were linked now: build.sh port calls this after everything compiled.
#   missing_symbols.sh <llvm folder> <ps5-kit's kit> <objects folder>...
set -euo pipefail
nm=$1/llvm-nm kit=$2; shift 2
objects=(); for d in "$@"; do objects+=("$d"/*.o); done
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
"$nm" -j --undefined-only "${objects[@]}" | grep -v ':$' | sort -u > "$tmp/wanted"
{
    # the sound's Opus and the pad, sound and start-up code of ps5-kit's own objects; its libraries and the graphics driver
    "$nm" -j --defined-only "${objects[@]}" "$kit"/obj/{host_ps5_platform,app_crt}.o "$kit"/obj/opus_*.o
    "$nm" -j --defined-only "$kit"/sdk/target/lib/{libps5platform,libc++,libc++abi,libunwind}.a "$kit"/lib/lib{clang_rt.builtins-x86_64,zstd,avcodec,avutil,swscale}.a \
        "$kit"/lib/libvulkan_radeon.ps5.a 2>/dev/null
    cat "$kit/link/exported.txt"
    # names the link gives to ps5-kit's own functions
    python3 -I -c 'import json, sys
for f in json.load(open(sys.argv[1]))["link"]["flags"]:
    if f.startswith("--defsym="): print(f[9:].split("=")[0])' "$kit/kit.json"
    printf "%s\n" __executable_start __dso_handle    # the linker script and the linker
} | grep -v ':$' | sort -u > "$tmp/there"
comm -23 "$tmp/wanted" "$tmp/there"
