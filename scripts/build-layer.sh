#!/usr/bin/env bash
# Builds the Vulkan layer for every architecture the plugin ships, on any Linux x86_64/aarch64 host (WSL included).
#
#   scripts/build-layer.sh              release libraries into bin/<arch>/
#   scripts/build-layer.sh --test       x86_64 test build (frame dumps, asserts) and the test game into build/test/
#
# Zig is the cross compiler: it carries its own libc and libc++, so the libraries need nothing but glibc 2.31, which
# every Steam runtime has. Zig, ZeroFG and the Vulkan headers are pinned below and downloaded into build/deps
# (set BUILD_DIR to build elsewhere).
set -euo pipefail

ZIG_VERSION=0.16.0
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
  git -C "$zerofg" apply "$root"/layer/patches/*.patch
fi
checkout https://github.com/KhronosGroup/Vulkan-Headers.git "$VULKAN_HEADERS_COMMIT" "$headers"

common=(-std=c++20 -O2 -fPIC -fvisibility=hidden -Wall -Wextra -Wno-missing-field-initializers -Wno-nullability-completeness -fno-sanitize=undefined
  -I"$zerofg/include" -I"$headers/include")
engine=(src/zerofg.cc src/df/df_context.cc src/rc7/rc7_context.cc src/hud/hud_layer.cc)

compile() { # arch objects-directory extra-flags...
  local arch=$1 out=$2 source pids=()
  shift 2
  local target=$arch-linux-gnu.$GLIBC
  local cpu=()
  # No CPU features beyond the architecture's baseline: the same library runs on every handheld.
  [[ $arch == aarch64 ]] && cpu=(-mcpu=generic) || cpu=(-mcpu=x86_64)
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
  "$zig" c++ -target "$arch-linux-gnu.$GLIBC" -shared "$@" -Wl,--no-undefined -Wl,-z,now -Wl,-z,nodelete \
    -Wl,--version-script="$root/layer/layer.map" "$objects"/*.o -lpthread -o "$out"
}

test_sources=()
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

for arch in aarch64 x86_64; do
  objects=$build/obj-$arch
  rm -rf "$objects"
  compile "$arch" "$objects"
  mkdir -p "$root/bin/$arch"
  link "$arch" "$objects" "$root/bin/$arch/libVkLayer_ZEROFG.so" -s
  ls -l "$root/bin/$arch/libVkLayer_ZEROFG.so"
done
cp "$root/layer/VkLayer_ZEROFG.json.in" "$root/bin/"
