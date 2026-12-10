# Installs the emsdk into EMERICK_WASM_TOOLCHAIN once and activates it in the shell that sources this file.
# Each Qt minor version is built with one emscripten version; Qt 6.11 names 4.0.7 in its qconfig.pri.
EMSDK_VERSION=4.0.7
toolchain=${EMERICK_WASM_TOOLCHAIN:-$HOME/.cache/emerick/wasm-toolchain}
mkdir -p "$toolchain"

emsdk=$toolchain/emsdk-$EMSDK_VERSION
if [ ! -f "$emsdk/.emerick-ready" ]; then
    mkdir -p "$emsdk"
    curl -fsSL "https://github.com/emscripten-core/emsdk/archive/refs/tags/$EMSDK_VERSION.tar.gz" \
        | tar xz -C "$emsdk" --strip-components=1
    "$emsdk/emsdk" install "$EMSDK_VERSION"
    "$emsdk/emsdk" activate "$EMSDK_VERSION"
    touch "$emsdk/.emerick-ready"
fi
# shellcheck disable=SC1091
source "$emsdk/emsdk_env.sh" > /dev/null 2>&1
