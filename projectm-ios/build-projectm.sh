#!/bin/bash
#
# Builds libprojectM (LGPL 2.1) for Wavecore's visualizer as a DYNAMIC framework and packs it into
# Vendor/projectM/projectM.xcframework (iOS arm64 device + iOS arm64 simulator).
#
# LGPL 2.1: Wavecore links projectM dynamically and embeds the framework (Embed & Sign). Never
# build or link it statically into the app binary. This script, the pinned tag/commit and the
# patch below are what anyone needs to rebuild the library and relink Wavecore against it.
#
# Upstream:  https://github.com/projectM-visualizer/projectm (tag and commit pinned below)
# Patch:     Vendor/projectM/patches/ios-opengles3.patch, applied to the pinned source:
#              - CMake: allow ENABLE_GLES on iOS and use OpenGLES.framework as OpenGL::GLES3
#              - projectM-opengl.h / SOIL2: include <OpenGLES/ES3/...> on iOS
#              - ProjectM::RenderFrame: draw the final image into the framebuffer the caller has
#                bound (iOS has no default framebuffer 0)
#
# Requirements: Xcode (xcrun, xcodebuild), git, cmake >= 3.21 (ninja is used when present).
# Usage:        Scripts/build-projectm.sh [--work-dir DIR]
#               PROJECTM_CMAKE=/path/to/cmake overrides the cmake on PATH.

set -euo pipefail

readonly PROJECTM_TAG="v4.1.8"
readonly PROJECTM_COMMIT="4967dc003e5206d7df3ff447287f7609c47d2343"
readonly PROJECTM_EVAL_COMMIT="e8c311e86f4d8c082e96e02b6a33525034eee6d4"
readonly PROJECTM_REPOSITORY="https://github.com/projectM-visualizer/projectm.git"
readonly PROJECTM_VERSION="4.1.8"
readonly DEPLOYMENT_TARGET="18.0"
readonly FRAMEWORK_NAME="projectM"
readonly FRAMEWORK_BUNDLE_ID="org.projectm-visualizer.projectM"

readonly script_directory="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
readonly repository_root="$(cd "$script_directory/.." && pwd -P)"
readonly vendor_directory="$repository_root/Vendor/projectM"
readonly patch_file="$vendor_directory/patches/ios-opengles3.patch"
readonly output_xcframework="$vendor_directory/$FRAMEWORK_NAME.xcframework"

work_directory=""
while [[ $# -gt 0 ]]; do
    case "$1" in
        --work-dir) work_directory="$2"; shift 2 ;;
        *) printf 'error: unknown argument %s\n' "$1" >&2; exit 2 ;;
    esac
done
if [[ -z "$work_directory" ]]; then
    work_directory="$(mktemp -d -t wavecore-projectm)"
fi
mkdir -p "$work_directory"
readonly work_directory="$(cd "$work_directory" && pwd -P)"

print_step() { printf '\n==> %s\n' "$1"; }
fail() { printf 'error: %s\n' "$1" >&2; exit 1; }

readonly cmake_tool="${PROJECTM_CMAKE:-$(command -v cmake || true)}"
[[ -n "$cmake_tool" && -x "$cmake_tool" ]] || fail "cmake not found (install it or set PROJECTM_CMAKE)."
command -v git >/dev/null || fail "git not found."
/usr/bin/xcrun --find xcodebuild >/dev/null || fail "Xcode command line tools not found."
[[ -f "$patch_file" ]] || fail "patch not found at $patch_file"

cmake_generator=(-G "Unix Makefiles")
ninja_tool="$(command -v ninja || true)"
if [[ -z "$ninja_tool" && -x "$(dirname "$cmake_tool")/ninja" ]]; then
    ninja_tool="$(dirname "$cmake_tool")/ninja"
fi
if [[ -n "$ninja_tool" ]]; then
    cmake_generator=(-G Ninja -DCMAKE_MAKE_PROGRAM="$ninja_tool")
fi

readonly source_directory="$work_directory/projectm"

print_step "Fetching projectM $PROJECTM_TAG"
rm -rf "$source_directory"
git -c advice.detachedHead=false clone --quiet --depth 1 --branch "$PROJECTM_TAG" \
    --recurse-submodules --shallow-submodules "$PROJECTM_REPOSITORY" "$source_directory"
actual_commit="$(git -C "$source_directory" rev-parse HEAD)"
[[ "$actual_commit" == "$PROJECTM_COMMIT" ]] \
    || fail "$PROJECTM_TAG resolves to $actual_commit, expected $PROJECTM_COMMIT."
actual_eval_commit="$(git -C "$source_directory/vendor/projectm-eval" rev-parse HEAD)"
[[ "$actual_eval_commit" == "$PROJECTM_EVAL_COMMIT" ]] \
    || fail "vendor/projectm-eval is $actual_eval_commit, expected $PROJECTM_EVAL_COMMIT."

print_step "Applying $(basename "$patch_file")"
git -C "$source_directory" apply --whitespace=nowarn "$patch_file"

# Builds one slice and leaves a finished projectM.framework in $work_directory/frameworks/<slice>.
build_slice() {
    local slice="$1" sdk="$2" platform_plist="$3"
    local build_directory="$work_directory/build/$slice"
    local install_directory="$work_directory/install/$slice"
    local framework_directory="$work_directory/frameworks/$slice/$FRAMEWORK_NAME.framework"

    print_step "Building $slice ($sdk, arm64)"
    rm -rf "$build_directory" "$install_directory" "$(dirname "$framework_directory")"
    "$cmake_tool" -S "$source_directory" -B "$build_directory" "${cmake_generator[@]}" \
        -DCMAKE_SYSTEM_NAME=iOS \
        -DCMAKE_OSX_SYSROOT="$sdk" \
        -DCMAKE_OSX_ARCHITECTURES=arm64 \
        -DCMAKE_OSX_DEPLOYMENT_TARGET="$DEPLOYMENT_TARGET" \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX="$install_directory" \
        -DBUILD_SHARED_LIBS=ON \
        -DENABLE_GLES=ON \
        -DENABLE_PLAYLIST=OFF \
        -DENABLE_SYSTEM_GLM=OFF \
        -DENABLE_SYSTEM_PROJECTM_EVAL=OFF \
        -DENABLE_SDL_UI=OFF \
        -DENABLE_DEBUG_POSTFIX=OFF \
        -DBUILD_TESTING=OFF \
        -DBUILD_DOCS=OFF \
        -DENABLE_INSTALL=ON
    "$cmake_tool" --build "$build_directory" --config Release --parallel
    "$cmake_tool" --install "$build_directory" --config Release

    local dylib
    dylib="$(find "$install_directory/lib" -maxdepth 1 -type f -name 'libprojectM-4*.dylib' | head -n 1)"
    [[ -n "$dylib" ]] || fail "no libprojectM-4 dylib was installed for $slice."

    mkdir -p "$framework_directory/Headers" "$framework_directory/Modules"
    cp "$dylib" "$framework_directory/$FRAMEWORK_NAME"
    install_name_tool -id "@rpath/$FRAMEWORK_NAME.framework/$FRAMEWORK_NAME" \
        "$framework_directory/$FRAMEWORK_NAME" 2>/dev/null
    strip -x "$framework_directory/$FRAMEWORK_NAME" 2>/dev/null

    # The public C API, flattened: the umbrella projectM.h includes every other header.
    local header
    for header in "$install_directory/include/projectM-4/"*.h; do
        sed -e 's|#include "projectM-4/\([^"]*\)"|#include "\1"|' "$header" \
            > "$framework_directory/Headers/$(basename "$header")"
    done
    [[ -f "$framework_directory/Headers/projectM.h" ]] || fail "projectM.h missing for $slice."

    cat > "$framework_directory/Modules/module.modulemap" <<MODULEMAP
framework module $FRAMEWORK_NAME {
    umbrella header "projectM.h"
    export *
    module * { export * }
}
MODULEMAP

    local info_plist="$framework_directory/Info.plist"
    /usr/bin/plutil -create xml1 "$info_plist"
    /usr/bin/plutil -insert CFBundleDevelopmentRegion -string en "$info_plist"
    /usr/bin/plutil -insert CFBundleExecutable -string "$FRAMEWORK_NAME" "$info_plist"
    /usr/bin/plutil -insert CFBundleIdentifier -string "$FRAMEWORK_BUNDLE_ID" "$info_plist"
    /usr/bin/plutil -insert CFBundleInfoDictionaryVersion -string 6.0 "$info_plist"
    /usr/bin/plutil -insert CFBundleName -string "$FRAMEWORK_NAME" "$info_plist"
    /usr/bin/plutil -insert CFBundlePackageType -string FMWK "$info_plist"
    /usr/bin/plutil -insert CFBundleShortVersionString -string "$PROJECTM_VERSION" "$info_plist"
    /usr/bin/plutil -insert CFBundleVersion -string "$PROJECTM_VERSION" "$info_plist"
    /usr/bin/plutil -insert CFBundleSupportedPlatforms -array "$info_plist"
    /usr/bin/plutil -insert CFBundleSupportedPlatforms.0 -string "$platform_plist" "$info_plist"
    /usr/bin/plutil -insert MinimumOSVersion -string "$DEPLOYMENT_TARGET" "$info_plist"

    # Ad-hoc signature only so the slice stays valid after install_name_tool/strip; Xcode signs
    # the embedded copy with the app's identity (Embed & Sign).
    /usr/bin/codesign --force --sign - --timestamp=none "$framework_directory" >/dev/null

    # Checks: a dynamic arm64 Mach-O for the right platform that exports the C API.
    local binary="$framework_directory/$FRAMEWORK_NAME"
    /usr/bin/file "$binary" | grep -q 'dynamically linked shared library' \
        || fail "$slice binary is not a dynamic library."
    [[ "$(/usr/bin/lipo -archs "$binary")" == "arm64" ]] || fail "$slice binary is not arm64 only."
    /usr/bin/nm -gU "$binary" | grep -q ' _projectm_create$' || fail "$slice does not export projectm_create."
    /usr/bin/otool -L "$binary" | tail -n +2 | grep -v -E '@rpath/projectM.framework|/System/Library/|/usr/lib/' \
        && fail "$slice links an unexpected library."
    printf '%s: %s\n' "$slice" "$(/usr/bin/vtool -show-build "$binary" | grep -E 'platform|minos' | tr -s ' ' | tr '\n' ' ')"
}

build_slice ios-arm64 iphoneos iPhoneOS
build_slice ios-arm64-simulator iphonesimulator iPhoneSimulator

print_step "Creating $FRAMEWORK_NAME.xcframework"
readonly staged_xcframework="$work_directory/$FRAMEWORK_NAME.xcframework"
rm -rf "$staged_xcframework"
/usr/bin/xcrun xcodebuild -create-xcframework \
    -framework "$work_directory/frameworks/ios-arm64/$FRAMEWORK_NAME.framework" \
    -framework "$work_directory/frameworks/ios-arm64-simulator/$FRAMEWORK_NAME.framework" \
    -output "$staged_xcframework" >/dev/null

mkdir -p "$vendor_directory"
rm -rf "$output_xcframework"
mv "$staged_xcframework" "$output_xcframework"

print_step "Done"
printf '%s (%s, %s)\n' "$output_xcframework" "$PROJECTM_TAG" "$PROJECTM_COMMIT"
du -sh "$output_xcframework"
