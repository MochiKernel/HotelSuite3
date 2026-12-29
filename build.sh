#!/bin/bash
# HotelSuite3: LM3 for the PS5, on a Mac with Apple silicon, Linux, or Windows with WSL (experimental).
#
#   ./build.sh test          the tests that need no game and no kit
#   ./build.sh port          compile the runtime for the PS5 and say what is still missing; needs no game
#   ./build.sh trial         every step up to the app folder, with a stand-in for the game; it cannot be played
#   ./build.sh <dump>        everything, from a folder with the decrypted exefs/ and romfs/ of your own copy (1.4.0), or its .nup
#   ./build.sh again         the same with the code of the last .nup, without the .nup
#   ./build.sh store         the small app for the PS5 stores, without game code; --test gives it its own tile
#
# Everything made goes into LM3_WORK (work/ beside this file). It is made from the game: keep it to yourself.
# Your own .pchtxt mods for 1.4.0, a folder each in LM3_MODS (work/mods), become switches of the settings menu.
# Other settings: PS5_KIT (~/ps5-kit), LLVM_BIN (Homebrew's llvm@18, or /usr/lib/llvm-18), LM3_OPT (-Os), LM3_JOBS (cores less two).
set -euo pipefail
root=$(cd -- "$(dirname -- "$0")" && pwd)
work=${LM3_WORK:-$root/work}
kit=${PS5_KIT:-$HOME/ps5-kit}/kit
system=$(uname -s)
if [ "$system" = Darwin ]; then llvm=/opt/homebrew/opt/llvm@18/bin; else llvm=/usr/lib/llvm-18/bin; fi
llvm=${LLVM_BIN:-$llvm}
brew=${HOMEBREW_PREFIX:-/opt/homebrew}      # only for the tests
opt=${LM3_OPT:--Os}
cores=$(getconf _NPROCESSORS_ONLN)
jobs=${LM3_JOBS:-$(( cores > 3 ? cores - 2 : 1 ))}

# The sources this is built on, each at one commit (Affogato's is the one Hotel Luigi names)
hotel=aef7d7f7bf17e56a5bf668108e6f77d23d307556
affogato=58718901af4f680dfca513a193377a11b0d424ef
affogato_gl=1929019ab844358f3c76aca6c109d072871994b8   # a later version, only for posix/GL/gl_android.h
glslang=e1b562a8bed273a02f30b59b66a5d499793cede5       # 16.6.0, Affogato's

# Only headers of these: Vulkan's, SDL's, Zstandard's and FFmpeg's (whose libraries are in ps5-kit)
vulkan_headers=6802bb4733b63ed5efd3adb308a6c885ef180ea1       # 1.4.363
sdl=829a65d769d935c4852f8159e964312c0957260a                  # 3.4.18
zstd=916e8e70b33317d469a41ee837e47317807815c8                 # 1.6.0
ffmpeg=946fcce07b6dcd0331c8cc609192aeff5e1924f8               # 9.0.2

native_rev=7f492b4c6f67a4e8c8c67a4272cfeef22abea9cc    # ps5-native-tool's source: mihawk-99/PS5_Vulkan, ps5-kit's version

stop() { echo "STOP: $*" >&2; exit 1; }
step() { echo; echo "== $*"; }

fetch() {   # <GitHub repository> <commit> <folder>
    if [ "$(git -C "$3" rev-parse HEAD 2>/dev/null || true)" != "$2" ] || [ ! -e "$3/.git" ]; then
        rm -rf "$3"
        git init -q "$3"
        git -C "$3" fetch -q --depth 1 "https://github.com/$1" "$2"
        git -C "$3" -c advice.detachedHead=false checkout -q FETCH_HEAD
    fi
}

fetch_headers() {   # <GitHub repository> <commit> <folder> <paths...>: these files of it alone
    local repo=$1 commit=$2 to=$3; shift 3
    [ "$(cat "$to/.ready" 2>/dev/null || true)" != "$commit" ] || return 0
    rm -rf "$to"
    git init -q "$to"
    git -C "$to" remote add origin "https://github.com/$repo"
    git -C "$to" sparse-checkout set --no-cone "$@"
    git -C "$to" fetch -q --depth 1 --filter=blob:none origin "$commit"
    git -C "$to" -c advice.detachedHead=false checkout -q FETCH_HEAD
    echo "$commit" > "$to/.ready"
}

headers() {
    local from="$work/header-sources" h
    mkdir -p "$from" "$work/headers"
    fetch_headers KhronosGroup/Vulkan-Headers $vulkan_headers "$from/vulkan" '/include/**/*.h'
    fetch_headers libsdl-org/SDL $sdl "$from/sdl" '/include/SDL3/*.h'
    fetch_headers facebook/zstd $zstd "$from/zstd" /lib/zstd.h /lib/zstd_errors.h
    fetch_headers FFmpeg/FFmpeg $ffmpeg "$from/ffmpeg" '/libavcodec/*.h' '/libavutil/*.h' '/libswscale/*.h'
    # the one header FFmpeg's configure makes that the others include
    [ -s "$from/ffmpeg/libavutil/avconfig.h" ] ||
        printf '#define AV_HAVE_BIGENDIAN 0\n#define AV_HAVE_FAST_UNALIGNED 1\n' > "$from/ffmpeg/libavutil/avconfig.h"
    for h in vulkan/include/vulkan vulkan/include/vk_video sdl/include/SDL3 zstd/lib/zstd.h zstd/lib/zstd_errors.h \
             ffmpeg/libavcodec ffmpeg/libavutil ffmpeg/libswscale; do
        ln -sfn "$from/$h" "$work/headers/$(basename "$h")"
    done
}

sources() {
    step "Sources"
    mkdir -p "$work"
    headers
    fetch Zexyen/Hotel-Luigi $hotel "$work/hotel-luigi"
    fetch Zexyen/Affogato $affogato "$work/hotel-luigi/affogato"
    python3 -I -B "$root/scripts/affogato_patch.py" "$work/hotel-luigi/affogato/runtime" "$work/runtime" \
        "$work/hotel-luigi/games/lm3/runtime" "$work/game-runtime"
    fetch KhronosGroup/glslang $glslang "$work/glslang"
    mkdir -p "$work/gl"
    [ -s "$work/gl/gl_android.h" ] || curl -sSfL -o "$work/gl/gl_android.h" \
        "https://raw.githubusercontent.com/Zexyen/Affogato/$affogato_gl/runtime/posix/GL/gl_android.h"
}

tests() {
    step "Tests"
    if [ "$system" != Darwin ]; then
        python3 -I -B "$root/tests/test_dump_check.py"
        python3 -I -B "$root/tests/test_mods.py"
        echo "the C tests: left out, they need a Mac"
        return 0
    fi
    local out f n=0; out=$(mktemp -d)
    local cc=(clang -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -Wall -Wextra -Werror -g -I"$root/src/runtime" -I"$root/src/platform")
    local checked=(-std=c11 -fsanitize=address,undefined)
    try() { local name=$1; shift; "${cc[@]}" "$@" "$root/tests/test_$name.c" -o "$out/test_$name" && "$out/test_$name" "$out"; }
    try logs "${checked[@]}" "$root"/src/runtime/{log,shader_fallback,trace}.c
    try cache_writer "${checked[@]}" "$root"/src/runtime/{cache_writer,log}.c
    rm -r "$out/cache"      # and again with everything written as during play
    try cache_writer "${checked[@]}" -DEARLY_US=0 "$root"/src/runtime/{cache_writer,log}.c
    try settings_file "${checked[@]}" "$root"/src/runtime/{settings_file,log}.c
    try save_mem "${checked[@]}" "$root"/src/runtime/{save_mem,log}.c
    try trophies "${checked[@]}" "$root"/src/runtime/{trophies,save_mem,settings_file,log}.c
    try pad_map "${checked[@]}" "$root/src/runtime/pad_map.c"
    try memory -std=c11 -O1 "$root/src/platform/memory.c"             # its faults are its own: no sanitizer
    try fiber -std=c11 -O2 -arch x86_64 "$root/src/platform/fiber.c"  # the console's processor, through Rosetta
    if [ -e "$brew/include/zstd.h" ]; then
        python3 -I -B "$root/tests/make_nup.py" "$out/nup"
        try nup "${checked[@]}" -isystem "$brew/include" "$root/src/platform/nup.c" -L"$brew/lib" -lzstd
    else echo "nup: left out (brew install zstd)"; fi
    if [ -e "$brew/include/libavcodec/avcodec.h" ] && command -v ffmpeg >/dev/null; then      # what it reads, FFmpeg's own reader has to read too
        for f in "300 -cluster_time_limit 500 -g 40" "50 -g 25 -live 1"; do
            # shellcheck disable=SC2086
            ffmpeg -v error -f lavfi -i testsrc=size=320x180:rate=30 -c:v libvpx-vp9 -deadline realtime -cpu-used 8 -frames:v $f "$out/$((++n)).webm"
            ffprobe -v error -show_entries packet=pts,size,flags -of csv=p=0 "$out/$n.webm" | sed 's/,\([K_]\).*/,\1/' >> "$out/packets"
        done
        mkdir "$out/ffmpeg"; for f in libavcodec libavutil; do ln -s "$brew/include/$f" "$out/ffmpeg/$f"; done
        "${cc[@]}" "${checked[@]}" -I"$root/src/compat" -isystem "$out/ffmpeg" "$root"/src/runtime/webm.c "$root/tests/test_webm.c" \
            -L"$brew/lib" -lavcodec -lavutil -o "$out/test_webm"
        "$out/test_webm" "$out"/[12].webm | diff - "$out/packets"
    else echo "webm: left out (brew install ffmpeg)"; fi
    if [ -f "$work/runtime/plat.h" ]; then                            # these need Affogato's sources
        local affogato=(-std=gnu11 -Wno-unused-parameter -Wno-sign-compare -I"$work/runtime" -isystem "$work/runtime/posix" -idirafter "$root/src/compat" -fsanitize=address,undefined)
        try audio "${affogato[@]}" "$root/src/platform/audio_ps5.c"
        try pad "${affogato[@]}" "$root/src/platform/pad_ps5.c" "$root/src/runtime/pad_map.c"
        local own="$work/hotel-luigi/affogato/runtime"                # the Mac's files and folders, before our changes for the PS5
        local mac=("${affogato[@]}" -w -fdeclspec -include malloc/malloc.h -Dmalloc_usable_size=malloc_size)
        clang -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -I"$own" -isystem "$own/posix" "${mac[@]}" -c "$own/plat_posix.c" -o "$out/plat_posix.o"
        try dlc "${mac[@]}" "$out/plat_posix.o" -Wl,-undefined,dynamic_lookup -Wl,-no_fixup_chains
        glslang "$work/obj/glslang-mac" -isysroot "$(xcrun --show-sdk-path)"
        try shader "${affogato[@]}" -w -fdeclspec -I"$work/glslang" "$work"/runtime/{mx_translate,vk_glslang_shim}.c \
            "$root"/src/runtime/{log,shader_fallback,trace}.c "$work"/obj/glslang-mac/*.o -lc++
        if command -v spirv-val >/dev/null; then
            for f in "$out"/*.spv; do spirv-val --target-env vulkan1.3 "$f"; done
            echo "spirv-val: ok"
        fi
    else echo "audio, pad, shader: left out until ./build.sh port has fetched Affogato"; fi
    python3 -I -B "$root/tests/test_dump_check.py"
    python3 -I -B "$root/tests/test_mods.py"
    rm -rf "$out"
}

tools() {
    local c get="brew install llvm@18"
    case $(uname -sm) in
        "Darwin arm64"|"Linux x86_64"|"Linux aarch64") ;;
        *) stop "this script is for a Mac with Apple silicon, Linux, or Windows with WSL" ;;
    esac
    [ "$system" = Darwin ] || get="on Ubuntu: sudo apt install clang-18 lld-18 llvm-18 g++ zlib1g-dev git curl python3 python3-zstandard"
    for c in clang ld.lld llvm-nm llvm-size llvm-readelf; do [ -x "$llvm/$c" ] || stop "no $c in $llvm ($get)"; done
    for c in git curl python3; do command -v $c > /dev/null || stop "$c is missing ($get)"; done
    [ -f "$kit/kit.json" ] || stop "ps5-kit is not in $(dirname "$kit") (github.com/Cloudiny/dkb-ps5-recomp)"
}

# The console's target, as ps5-kit compiles its own files. No debug information, and each function in a section of its own, so
# that the linker can leave out what is not used: the loaded program has to fit in the PS5's 720 MB of flexible memory.
ps5=(-target x86_64-sie-ps5 -march=znver2 -mcx16 -fvisibility-nodllstorageclass=default -fno-stack-protector -fno-plt
     -femulated-tls -ffp-contract=off -fno-strict-aliasing -ffunction-sections -fdata-sections -fdenormal-fp-math=ieee -g0)

compile_all() {   # <objects folder> <flags file>; the sources' paths on stdin. Leaves <name>.o or <name>.err for each
    export LM3_CLANG="$llvm/clang" LM3_OUT="$1" LM3_FLAGS="$2"
    mkdir -p "$1"
    tr '\n' '\0' | xargs -0 -P "$jobs" -n 1 bash -c '
        o=$(basename "$1"); o="$LM3_OUT/${o%.*}"
        # an object is made again when its source or the flags file is newer
        if [ -f "$o.o" ] && [ "$o.o" -nt "$1" ] && [ "$o.o" -nt "$LM3_FLAGS" ]; then exit 0; fi
        rm -f "$o.o"
        if "$LM3_CLANG" @"$LM3_FLAGS" -c "$1" -o "$o.o" 2> "$o.err"; then rm -f "$o.err"; else rm -f "$o.o"; fi' _
}
flags_file() {   # <file> <flags...>: one quoted argument a line; written only when it changed
    local file=$1 a; shift
    for a in "$@"; do a=${a//\\/\\\\}; printf '"%s"\n' "${a//\"/\\\"}"; done > "$file.new"
    if cmp -s "$file.new" "$file"; then rm "$file.new"; else mv "$file.new" "$file"; fi
}

glslang() {   # <objects folder> <flags...>: what glslang's CMake files would do, without HLSL and the optimizer
    local out=$1 src="$work/glslang" made="$work/glslang-made" f files=() bad; shift
    mkdir -p "$made/glslang"
    [ -s "$made/glslang/build_info.h" ] || python3 -I "$src/build_info.py" "$src" -i "$src/build_info.h.tmpl" -o "$made/glslang/build_info.h"
    for f in "$src"/glslang/{GenericCodeGen,MachineIndependent,MachineIndependent/preprocessor,CInterface,ResourceLimits,OSDependent/Unix}/*.cpp \
             "$src"/SPIRV/*.cpp "$src"/SPIRV/CInterface/*.cpp; do files+=("$f"); done
    flags_file "$out.flags" "$@" -std=c++17 -O2 -w -fno-exceptions -fno-rtti -DENABLE_SPIRV -DENABLE_OPT=0 -I"$src" -I"$made"
    printf '%s\n' "${files[@]}" | compile_all "$out" "$out.flags"
    bad=$(find "$out" -name '*.err' | wc -l | tr -d ' ')
    [ "$bad" = 0 ] || { grep -hm1 'error:' "$out"/*.err | head -5; stop "$bad files of glslang did not compile"; }
    echo "glslang: ${#files[@]} files"
}

shader_compiler() {
    step "Shader compiler for the PS5"
    # The renderer translates the game's shaders to GLSL while the game runs, and glslang makes the driver's SPIR-V of that.
    mkdir -p "$work/obj"
    glslang "$work/obj/glslang" "${ps5[@]}" -isysroot "$kit/sdk" -isystem "$kit/sdk/target/include/c++/v1" -isystem "$kit/sdk/target/include"
}

port() {
    shader_compiler
    step "Runtime for the PS5"
    local game="$work/game-runtime" rt="$work/runtime" f files=()
    flags_file "$work/runtime.flags" "${ps5[@]}" -Os -w -ferror-limit=0 -isysroot "$kit/sdk" -isystem "$kit/sdk/target/include" \
        -D_GNU_SOURCE "-D__declspec(x)=" -D__stdcall= -D__cdecl= "-DVERSION=\"$(cat "$root/VERSION")\"" \
        "-Dfn_table=(*game_fn_table_p)" "-Dfn_table_count=(*game_fn_table_count_p)" \
        "-Ddyn_syms=(*game_dyn_syms_p)" "-Ddyn_sym_count=(*game_dyn_sym_count_p)" \
        -Werror=implicit-function-declaration -Werror=incompatible-function-pointer-types -Werror=int-conversion \
        -include "$root/src/compat/ps5.h" -I"$root/src/compat" -I"$root/src/runtime" -I"$root/src/platform" \
        -I"$rt/split" -I"$rt" -I"$game" -I"$rt/gen_static" -I"$rt/posix" -I"$work/gl" -I"$work/glslang" -idirafter "$work/headers"
    # a changed header of ours, or another patch, counts as changed flags: everything is compiled again
    [ -z "$(find "$root/src" "$root/scripts/affogato_patch.py" \( -name '*.h' -o -name '*.py' \) -newer "$work/runtime.flags")" ] || touch "$work/runtime.flags"
    # Affogato's list (tools/agbuild/src/link.rs HOST_SOURCES) and the game's own files. Left out: nnpad_sdl.c, nnpad_renhdrum.c
    # and plat_audio_sdl.c, which src/platform replaces, and presence.c (Discord), which src/runtime/floor_watch.c replaces
    for f in hostrt boot nnsdk libcxx os_threads nvn_stub nvn_gl nvn_vk nvn_reflex mx_translate tex_decode tex_pack nnfs clib \
             nntime nnhid display nnpl nnfontll nnmovie nnmovie_mf nnmisc nnaudio \
             nniostream nncxxrt nncxxlib nnlibc2 sdklift_rt nnsdk2 nnnet mp_net nnfsdir nnunwind nvn_sdk nvn_c4 nvn_c5 \
             gfx_options hitch r2_imports b3_imports watch gamedll pcmenu plat_posix vk_glslang_shim; do files+=("$rt/$f.c"); done
    for f in game_shim_eh lm3_imports prompts xbox_art debug_menu; do files+=("$game/$f.c"); done
    for f in "$root"/src/{runtime,platform}/*.c; do files+=("$f"); done
    # what an earlier list left behind
    for f in "$work"/obj/runtime/*.o; do
        [ ! -e "$f" ] || printf '%s\n' "${files[@]}" | grep -q "/$(basename "$f" .o)\.c$" || rm "$f"
    done
    printf '%s\n' "${files[@]}" | compile_all "$work/obj/runtime" "$work/runtime.flags"

    local bad=0 name
    for f in "${files[@]}"; do
        name=$(basename "$f" .c)
        [ -f "$work/obj/runtime/$name.o" ] && continue
        bad=$((bad + 1))
        printf '  %-16s %3d errors, first: %s\n' "$name.c" "$(grep -c 'error:' "$work/obj/runtime/$name.err" || true)" \
            "$(grep -m1 'error:' "$work/obj/runtime/$name.err" | sed 's/.*error: //' | cut -c1-90)"
    done
    echo "$(( ${#files[@]} - bad )) of ${#files[@]} files compile for the PS5"
    [ $bad = 0 ] || return 1
    "$root/scripts/missing_symbols.sh" "$llvm" "$kit" "$work/obj/runtime" "$work/obj/glslang" > "$work/missing.txt"
    echo "$(wc -l < "$work/missing.txt" | tr -d ' ') names are still missing ($work/missing.txt):"
    awk '/^(ag_|game_|sdk_|f_7|h_|resume_|fn_table|dyn_sym)/ {made++; next} {other = other " " $0}
         END {printf "  %d are made from your dump, other:%s\n", made, other ? other : " none"}' "$work/missing.txt"
}

translator() {   # Affogato's, which is written in Rust
    step "Translator"
    local cargo; cargo=$(command -v cargo || true)
    [ -n "$cargo" ] || [ ! -x "$HOME/.cargo/bin/cargo" ] || cargo="$HOME/.cargo/bin/cargo"      # rustup's, in a Terminal opened before it
    if [ -x "$work/rust/cargo/bin/cargo" ]; then
        cargo="$work/rust/cargo/bin/cargo"; export CARGO_HOME="$work/rust/cargo" RUSTUP_HOME="$work/rust/rustup"
    fi
    [ -n "$cargo" ] || stop "Affogato's translator is written in Rust: install it from rustup.rs (about 0.5 GB)"
    "$cargo" build -q --release --manifest-path "$work/hotel-luigi/affogato/tools/agbuild/Cargo.toml" 2> "$work/translator.log" ||
        { tail -20 "$work/translator.log"; stop "the translator did not compile"; }
    agbuild="$work/hotel-luigi/affogato/tools/agbuild/target/release/agbuild"
}

native_tool() {   # makes the console's executable; ps5-kit's own is a Linux program, so its source, of the same version
    native="$work/ps5-native-tool/ps5-native-tool"
    [ ! -x "$native" ] || return 0
    local f src; src=$(dirname "$native")
    mkdir -p "$src"
    for f in native_app_builder.cpp self_container.cpp self_container.hpp elf_object.cpp elf_object.hpp sce_module_writer.cpp sce_module_writer.hpp hash.hpp; do
        curl -sSfL -o "$src/$f" "https://raw.githubusercontent.com/mihawk-99/PS5_Vulkan/$native_rev/tooling/native/$f"
    done
    local cxx=clang++; [ "$system" = Darwin ] || cxx=g++
    $cxx -std=c++20 -O2 "$src"/*.cpp -lz -o "$native"
}

game() {   # <repository folder with targets/exefs/{main.elf,sdk}> <objects folder>
    local repo=$1 out=$2 n
    if [ -z "${3:-}" ]; then
        step "Your mods"
        python3 -I -B "$root/scripts/mods.py" "${LM3_MODS:-$work/mods}" "$dump/exefs/main" "$repo/targets/exefs/main.switches"
    fi
    step "Translating the game's ARM64 code to C"
    "$agbuild" tables "$repo" > "$out.log" && "$agbuild" lift "$repo/targets/exefs/main.elf" "$repo/build/gen_eh" ${3:-} >> "$out.log" ||
        { tail -20 "$out.log"; stop "the game was not translated"; }

    if [ "${3:-}" = --no-patches ]; then      # the stand-in's sdk has not all of these (smoke.rs gives them a value too)
        local h="$repo/affogato/runtime/gen/nvn_sdk_addrs.h"
        for n in $(grep -oE 'SDKA_[A-Za-z0-9_]+' "$work/runtime/ag_tables.c" | sort -u); do
            grep -q "#define $n " "$h" || echo "#define $n 0x10000ull" >> "$h"
        done
    fi

    step "Compiling it for the PS5 ($opt)"
    # Affogato's flags for translated code (compile.rs lifted_flags), with its own small set of C headers
    flags_file "$out.flags" "${ps5[@]}" "$opt" -w -fno-slp-vectorize "-Dinline=inline __attribute__((always_inline))" \
        -nostdlibinc -isystem "$work/runtime/freestanding" -I"$work/runtime" -I"$repo/build/gen_eh"
    find "$repo/build/gen_eh" -name '*.c' | compile_all "$out" "$out.flags"
    # the tables: link.rs, table_flags. Not with the runtime's split/ folder, whose headers have the same names
    flags_file "$out-tables.flags" "${ps5[@]}" "$opt" -w "-D__declspec(x)=" \
        -nostdlibinc -isystem "$work/runtime/freestanding" -I"$work/runtime" -I"$repo/affogato/runtime/gen"
    printf '%s\n' "$repo"/affogato/runtime/gen/{sdkdata,sdklift_gen}.c "$work/runtime/ag_tables.c" | compile_all "$out-tables" "$out-tables.flags"
    n=$(find "$out" "$out-tables" -name '*.err' | wc -l | tr -d ' ')
    [ "$n" = 0 ] || { grep -hm1 'error:' "$out"/*.err "$out-tables"/*.err 2>/dev/null | head -5; stop "$n files of the game did not compile"; }
    "$llvm/llvm-size" -t "$out"/*.o "$out-tables"/*.o | tail -1 | awk '{printf "the game'\''s code: %.1f MB\n", $4 / 1048576}'
}

app() {   # <link folder> <out folder> <the game's objects folder>...
    step "Linking"
    local link=$1 out=$2; shift 2
    native_tool
    mkdir -p "$link" "$out"
    python3 -B "$root/scripts/link.py" "$(dirname "$kit")" "$llvm" "$native" "$root/title" "$link" "$out" \
        "$work/obj/runtime" "$work/obj/glslang" "$@"
}

trial() {   # every step with Affogato's stand-in for a game: generated functions, nothing of Nintendo's. It cannot be played
    local t="$work/trial" src="$work/hotel-luigi" repo name fake
    repo="$t/repo"; fake="$src/affogato/tools/agbuild/testdata/fake_main"
    translator
    rm -rf "$t"
    mkdir -p "$repo/affogato/runtime/gen" "$repo/games/lm3/lifter" "$repo/targets/exefs" "$repo/build" "$t/obj/standin"
    cp -R "$src/affogato/runtime/gen_static" "$repo/affogato/runtime/"
    cp "$src/games/lm3/lifter/sdklift_install.txt" "$repo/games/lm3/lifter/"
    cp "$fake/roots.txt" "$repo/games/lm3/lifter/sdklift_roots.txt"
    cp "$fake/sdk.nso" "$repo/targets/exefs/sdk"
    "$agbuild" nso2elf "$fake/main.nso" "$repo/targets/exefs/main.elf" > /dev/null
    game "$repo" "$t/obj/game" --no-patches
    # what only the real game has, as Affogato's own check does it (smoke.rs)
    port || stop "the runtime does not compile"
    "$root/scripts/missing_symbols.sh" "$llvm" "$kit" "$work/obj/runtime" "$work/obj/glslang" "$t/obj/game" "$t/obj/game-tables" > "$t/missing.txt"
    name=$(grep -vE '^f_71' "$t/missing.txt" || true)
    [ -z "$name" ] || stop "still missing: $(echo $name)"
    sed 's/.*/void &(void *c) { (void)c; }/' "$t/missing.txt" > "$t/standin.c"
    "$llvm/clang" "${ps5[@]}" -c "$t/standin.c" -o "$t/obj/standin/standin.o"
    app "$t/link" "$t/out" "$t/obj/game" "$t/obj/game-tables" "$t/obj/standin"
}

case ${1:-} in
    ""|-h|--help) sed -n '2,13s/^# \{0,1\}//p' "$0"; exit 0 ;;
    test) tests; exit ;;
    trial) tools; sources; trial; exit ;;
    store) mkdir -p "$work"; native_tool
        PS5_KIT=$(dirname "$kit") LLVM_BIN=$llvm LM3_WORK=$work PS5_NATIVE_TOOL=$native python3 -B "$root/scripts/store_zip.py" "${@:2}"; exit ;;
    port) tools; sources; port || stop "the runtime does not compile"; exit ;;
esac
[ $# = 1 ] || stop "one dump at a time"
tools
step "Your dump"
mkdir -p "$work"
case $1 in
    again) dump="$work/dump"; [ -f "$dump/exefs/main" ] || stop "no .nup was built before: give its path" ;;
    *.nup) dump="$work/dump"; python3 -I -B "$root/scripts/dump_check.py" "$1" "$(dirname "$kit")" "$dump" ;;
    *) dump=$(cd "$1" && pwd); python3 -I -B "$root/scripts/dump_check.py" "$dump" ;;
esac
free=$(df -Pk "$work" | awk 'NR == 2 {print int($4 / 1048576)}')
need=2; [ ! -x "$work/ps5-native-tool/ps5-native-tool" ] || need=1      # the first build also makes the tools
[ "$free" -ge $need ] || stop "only $free GB free for $work: set LM3_WORK to a folder on another disk"
sources
translator
repo="$work/hotel-luigi"
mkdir -p "$repo/targets/exefs" "$work/obj"
cp "$dump/exefs/sdk" "$repo/targets/exefs/sdk"
"$agbuild" nso2elf "$dump/exefs/main" "$repo/targets/exefs/main.elf" > /dev/null
game "$repo" "$work/obj/game"
port || stop "the runtime does not compile"
app "$work/link" "$work/out" "$work/obj/game" "$work/obj/game-tables"
id=$(sed -n 's/.*"titleId": "\(.*\)".*/\1/p' "$root/title/sce_sys/param.json")
cp "$repo/targets/exefs/main.elf" "$repo/targets/exefs/sdk.elf" "$dump/exefs/main.npdm" "$work/out/$id/"
echo
echo "Copy to the PS5:"
echo "  $work/out/$id  ->  /data/homebrew/$id"
case $1 in
    again) echo "  (the game's data does not change)" ;;
    *.nup) echo "  $1  ->  /data/lm3recomp/   (unpacked there at the first start, with its DLC)" ;;
    *) echo "  $dump/romfs  ->  /data/homebrew/$id/romfs   (7.5 GB, once)" ;;
esac
