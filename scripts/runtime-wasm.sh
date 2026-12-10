#!/usr/bin/env bash
# Builds the runtime for WebAssembly into <build dir>/dist beside its JavaScript: runtime-wasm.sh [build dir]
# It installs the emsdk into EMERICK_WASM_TOOLCHAIN once, as viewer-wasm.sh does.
set -euo pipefail

source_dir=$(cd "$(dirname "$0")/.." && pwd)
build_dir=${1:-$source_dir/build/runtime-wasm}
jobs=${JOBS:-4}

# shellcheck disable=SC1091
source "$source_dir/scripts/wasm-emsdk.sh"

emcmake cmake -S "$source_dir" -B "$build_dir" -G Ninja -DCMAKE_BUILD_TYPE=MinSizeRel \
    -DEMERICK_RUNTIME_ONLY=ON -DEMERICK_BUILD_TESTS=OFF
cmake --build "$build_dir" -j "$jobs" --target emerick_runtime_wasm

dist=$build_dir/dist
rm -rf "$dist"
mkdir -p "$dist"
cp "$build_dir"/src/runtime/js/emerick_runtime.wasm "$source_dir"/src/runtime/js/*.js "$dist/"
for file in "$dist"/*; do
    printf '%-24s %9d bytes, %9d gzip\n' "$(basename "$file")" "$(wc -c < "$file")" "$(gzip -9c "$file" | wc -c)"
done
