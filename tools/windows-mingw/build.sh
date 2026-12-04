#!/usr/bin/env bash
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
: "${QT_WINDOWS_PATH:?Set QT_WINDOWS_PATH to the Windows mingw_64 Qt kit}"
: "${QT_HOST_PATH:?Set QT_HOST_PATH to the matching Linux gcc_64 Qt kit}"
: "${WINDOWS_OPENSSL:?Set WINDOWS_OPENSSL to the extracted MSYS2 ucrt64 OpenSSL prefix}"
export MINGW_BIN="${MINGW_BIN:-/usr/bin}"
export MINGW_SYSROOT="${MINGW_SYSROOT:-/usr/x86_64-w64-mingw32}"
export PATH="$MINGW_BIN:$PATH"
output=${1:-"$root/build-windows-x64"}
jobs=${JOBS:-4}
cmake -G Ninja -S "$root/fincept-qt" -B "$output" \
    -DCMAKE_TOOLCHAIN_FILE="$here/toolchain.cmake" \
    -DQT_HOST_PATH="$QT_HOST_PATH" -DCMAKE_PREFIX_PATH="$QT_WINDOWS_PATH;$WINDOWS_OPENSSL" \
    -DOPENSSL_ROOT_DIR="$WINDOWS_OPENSSL" -DOPENSSL_CRYPTO_LIBRARY="$WINDOWS_OPENSSL/lib/libcrypto.dll.a" \
    -DOPENSSL_SSL_LIBRARY="$WINDOWS_OPENSSL/lib/libssl.dll.a" \
    -DFINCEPT_QT_PIN_MODE=EXACT -DFINCEPT_DEV_BUILD=ON -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_C_FLAGS_RELEASE="-O1 -DNDEBUG" -DCMAKE_CXX_FLAGS_RELEASE="-O1 -DNDEBUG -Wa,-mbig-obj" \
    -DFINCEPT_MAX_COMPILE_JOBS="$jobs" -DDEPLOY_QT=OFF -DFINCEPT_DOWNLOAD_YTDLP=OFF \
    -DFETCHCONTENT_SOURCE_DIR_QXLSX="$root/vendor/qxlsx" -DFETCHCONTENT_SOURCE_DIR_ED25519="$root/vendor/ed25519" \
    -DFETCHCONTENT_SOURCE_DIR_MD4C="$root/vendor/md4c" -DFETCHCONTENT_SOURCE_DIR_QGEOVIEW="$root/vendor/qgeoview" \
    -DFETCHCONTENT_SOURCE_DIR_QTADS="$root/vendor/qtads"
cmake --build "$output" --target VeloTerminal --parallel "$jobs"
