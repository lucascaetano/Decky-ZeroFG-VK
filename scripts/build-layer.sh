#!/usr/bin/env bash
# Builds the Steam Deck x86_64 layer on Linux (WSL included).
#
#   scripts/build-layer.sh              release library into bin/x86_64/
#   scripts/build-layer.sh --test       x86_64 test build (frame dumps, asserts) and the test game into build/test/
#   scripts/build-layer.sh --benchmark  standalone scene for the optional on-device test
#
# Zig is the cross compiler: it carries its own libc and libc++, so the libraries need nothing but glibc 2.31, which
# every Steam runtime has. Zig, ZeroFG and the Vulkan headers are pinned below and downloaded into build/deps
# (set BUILD_DIR to build elsewhere).
set -euo pipefail

ZIG_VERSION=0.16.0
GLSLANG_VERSION=16.7.0
GLSLANG_SHA=d0b5b4e5c49555481787cbe609dc1852e5b3c2c077d2ff2c1c1286f2d8697b9c
ZEROFG_COMMIT=1e4b887c535d68d94051a9603026d04f60994e0b # v1.3.0
VULKAN_HEADERS_COMMIT=8d6039a455a7ecc7d2a592ff97f62db4e59b70bf # v1.4.356
GLIBC=2.31

root=$(cd "$(dirname "$0")/.." && pwd)
build=${BUILD_DIR:-$root/build}
deps=$build/deps
mkdir -p "$deps"

case "$(uname -m)" in
  x86_64) zig_sha=70e49664a74374b48b51e6f3fdfbf437f6395d42509050588bd49abe52ba3d00 ;;
  *) zig_sha= ;;
esac
zig=${ZIG:-$deps/zig-$ZIG_VERSION/zig}
if [[ ! -x $zig ]]; then
  [[ -n $zig_sha ]] || { echo "No pinned Zig for $(uname -m): set ZIG to a Zig $ZIG_VERSION binary" >&2; exit 1; }
  archive=$deps/zig.tar.xz
  curl -fsSL -o "$archive" "https://ziglang.org/download/$ZIG_VERSION/zig-$(uname -m)-linux-$ZIG_VERSION.tar.xz"
  echo "$zig_sha  $archive" | sha256sum -c -
  mkdir -p "$deps/zig-$ZIG_VERSION"
  tar -xf "$archive" -C "$deps/zig-$ZIG_VERSION" --strip-components=1
  rm "$archive"
fi

checkout() { # url commit directory
  if [[ $(git -C "$3" rev-parse HEAD 2>/dev/null || true) != "$2" ]]; then
    rm -rf "$3"
    git init -q "$3"
    git -C "$3" fetch -q --depth 1 "$1" "$2"
    git -C "$3" checkout -q FETCH_HEAD
  fi
}
zerofg=${ZEROFG_DIR:-$deps/zerofg}
headers=$deps/vulkan-headers
if [[ -z ${ZEROFG_DIR:-} ]]; then
  checkout https://github.com/ZeroFGLabs/ZeroFG.git "$ZEROFG_COMMIT" "$zerofg"
  git -C "$zerofg" checkout -q -- .
  for patch in "$root"/layer/patches/*.patch; do git -C "$zerofg" apply "$patch"; done
fi
checkout https://github.com/KhronosGroup/Vulkan-Headers.git "$VULKAN_HEADERS_COMMIT" "$headers"

common=(-std=c++20 -O2 -fPIC -fvisibility=hidden -Wall -Wextra -Wno-missing-field-initializers -Wno-nullability-completeness -fno-sanitize=undefined
  -I"$zerofg/include" -I"$headers/include" -I"$build/generated")
engine=(src/zerofg.cc src/df/df_context.cc src/rc7/rc7_context.cc src/hud/hud_layer.cc)

compile() { # arch objects-directory extra-flags...
  local arch=$1 out=$2 source pids=()
  shift 2
  local target=$arch-linux-gnu.$GLIBC
  local cpu=(-mcpu=x86_64)
  mkdir -p "$out"
  for source in "${engine[@]}"; do
    "$zig" c++ -target "$target" "${cpu[@]}" "${common[@]}" -w -I"$zerofg/src" -I"$zerofg/shaders/prebuilt/rc3" "$@" \
      -c "$zerofg/$source" -o "$out/$(basename "$source").o" &
    pids+=($!)
  done
  for source in "$root"/layer/src/*.cpp ${test_sources[@]+"${test_sources[@]}"}; do
    "$zig" c++ -target "$target" "${cpu[@]}" "${common[@]}" -I"$root/layer/src" "$@" \
      -c "$source" -o "$out/$(basename "$source").o" &
    pids+=($!)
  done
  local pid
  for pid in "${pids[@]}"; do wait "$pid"; done
}

# nodelete: the loader unloads layers with the instance, but static destructors (and ZeroFG's, and libc++'s) run at exit.
link() { # arch objects-directory output flags...
  local arch=$1 objects=$2 out=$3
  shift 3
  # Use the same order as compilation. Avoid stale objects from previous builds.
  local source files=()
  for source in "${engine[@]}" "$root"/layer/src/*.cpp ${test_sources[@]+"${test_sources[@]}"}; do
    files+=("$objects/$(basename "$source").o")
  done
  "$zig" c++ -target "$arch-linux-gnu.$GLIBC" -Wno-nullability-completeness -shared "$@" -Wl,--no-undefined -Wl,-z,now -Wl,-z,nodelete \
    -Wl,--version-script="$root/layer/layer.map" "${files[@]}" -lpthread -o "$out"
}

test_sources=()
if [[ ${1:-} == --benchmark ]]; then
  mkdir -p "$build/benchmark"
  "$zig" c++ -target "x86_64-linux-gnu.$GLIBC" "${common[@]}" -s -DZFGL_ON_DEVICE=1 \
    "$root/layer/tests/test_game.cpp" -ldl -lpthread -o "$build/benchmark/scene"
  echo "Benchmark scene in $build/benchmark/scene"
  exit 0
fi

# glslang emits a header only in the build directory. Nothing is compiled or
# downloaded on the Deck at install time. GLSLANG can name an existing compiler.
glslang=${GLSLANG:-$deps/glslang-$GLSLANG_VERSION/bin/glslang}
if [[ -z ${GLSLANG:-} && ! -x $glslang ]]; then
  archive=$deps/glslang.tar.gz
  curl -fsSL -o "$archive" "https://github.com/KhronosGroup/glslang/releases/download/$GLSLANG_VERSION/glslang-$GLSLANG_VERSION-linux-x86_64-release.tar.gz"
  echo "$GLSLANG_SHA  $archive" | sha256sum -c -
  mkdir -p "$deps/glslang-$GLSLANG_VERSION"
  tar -xf "$archive" -C "$deps/glslang-$GLSLANG_VERSION"
  rm "$archive"
fi
mkdir -p "$build/generated"
"$glslang" -V --target-env vulkan1.1 --vn deck_predict_spv -o "$build/generated/deck_predict.h" "$root/layer/shaders/deck_predict.comp"
"$glslang" -V --target-env vulkan1.1 -DDECK_RGBA=1 --vn deck_predict_rgba_spv -o "$build/generated/deck_predict_rgba.h" "$root/layer/shaders/deck_predict.comp"
for n in cam dense down up; do
  "$glslang" -V --target-env vulkan1.1 -I"$zerofg/shaders/df" --vn "deck_df_${n}_spv" -o "$build/generated/deck_df_${n}.h" "$zerofg/shaders/df/df_${n}.comp"
done
"$glslang" -V --target-env vulkan1.1 -I"$zerofg/shaders/df" -DZFG_DF_LANES=8 --vn deck_df_patch_q8_spv -o "$build/generated/deck_df_patch_q8.h" "$zerofg/shaders/df/df_patch_q.comp"

if [[ ${1:-} == --test ]]; then
  test_sources=("$root/layer/tests/dump.cpp")
  out=$build/test
  rm -rf "$out"
  compile x86_64 "$out/obj" -g -DZFGL_DUMP=1
  link x86_64 "$out/obj" "$out/libVkLayer_ZEROFG.so"
  sed 's#@LIBRARY@#./libVkLayer_ZEROFG.so#; s#@SUFFIX@##' "$root/layer/VkLayer_ZEROFG.json.in" >"$out/VkLayer_ZEROFG.json"
  "$zig" c++ -target "x86_64-linux-gnu.$GLIBC" "${common[@]}" -g "$root/layer/tests/test_game.cpp" -ldl -lpthread \
    -o "$out/test_game"
  "$zig" c++ -target "x86_64-linux-gnu.$GLIBC" "${common[@]}" -g -shared "$root/layer/tests/fake_display.cpp" -Wl,-z,nodelete -o "$out/libVkLayer_fake_display.so"
  "$zig" c++ -target "x86_64-linux-gnu.$GLIBC" "${common[@]}" -I"$root/layer/src" "$root/layer/tests/units.cpp" -o "$out/units"
  "$out/units"
  mkdir -p "$out/explicit"
  sed 's#@LIBRARY@#../libVkLayer_fake_display.so#; s#VK_LAYER_ZEROFG_frame_generation@SUFFIX@#VK_LAYER_TEST_fake_display#;
    /able_environment/,/}/d; s#^    },$#    }#' "$root/layer/VkLayer_ZEROFG.json.in" >"$out/explicit/VkLayer_fake_display.json"
  "$zig" c++ -target "x86_64-linux-gnu.$GLIBC" "${common[@]}" "$zerofg/tools/inline_pacer_check.cc" -o "$out/pacer_check"
  echo "Test build in $out"
  exit 0
fi

objects=$build/obj-x86_64
rm -rf "$objects"
compile x86_64 "$objects"
mkdir -p "$root/bin/x86_64"
link x86_64 "$objects" "$root/bin/x86_64/libVkLayer_ZEROFG.so" -s
ls -l "$root/bin/x86_64/libVkLayer_ZEROFG.so"
cp "$root/layer/VkLayer_ZEROFG.json.in" "$root/bin/"
