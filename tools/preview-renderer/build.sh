#!/bin/bash
set -euo pipefail

tool_directory="$(cd "$(dirname "$0")" && pwd)"
vendor="$(cd "$tool_directory/../../vendor" && pwd)"
cmake_tool="${CMAKE:-cmake}"
if [[ -x "$vendor/cmake-local/bin/cmake" && -z "${CMAKE:-}" ]]; then
    cmake_tool="$vendor/cmake-local/bin/cmake"
fi

python3 "$tool_directory/configure-projectm.py" "$vendor/projectm"

"$cmake_tool" -S "$vendor/projectm" -B "$vendor/build-projectm" \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=arm64 \
    -DCMAKE_INSTALL_PREFIX="$vendor/install-projectm" \
    -DENABLE_GLES=OFF -DBUILD_SHARED_LIBS=ON -DENABLE_INSTALL=ON \
    -DENABLE_SYSTEM_PROJECTM_EVAL=OFF -DENABLE_SYSTEM_GLM=OFF \
    -DENABLE_PLAYLIST=OFF -DENABLE_SDL_UI=OFF -DBUILD_TESTING=OFF -DBUILD_DOCS=OFF
"$cmake_tool" --build "$vendor/build-projectm" --parallel
"$cmake_tool" --install "$vendor/build-projectm"

"$cmake_tool" -S "$tool_directory" -B "$vendor/build-renderer" \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=arm64 \
    -DCMAKE_PREFIX_PATH="$vendor/install-projectm" \
    -DWEBP_LIBRARY="${WEBP_LIBRARY:-$vendor/webp-local/libwebp.7.dylib}"
"$cmake_tool" --build "$vendor/build-renderer" --parallel
