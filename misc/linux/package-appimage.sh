#!/usr/bin/env bash
set -euo pipefail

repo_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)
build_dir=${1:-"$repo_dir/bin"}
build_dir=$(cd -- "$build_dir" && pwd)
cache="$build_dir/CMakeCache.txt"
linuxdeploy=${LINUXDEPLOY:-linuxdeploy}

if [[ ${STAGE_ONLY:-0} != 1 ]] && ! command -v "$linuxdeploy" >/dev/null 2>&1; then
    printf 'linuxdeploy not found. Set LINUXDEPLOY to its executable path.\n' >&2
    exit 1
fi
if [[ ! -f "$cache" ]]; then
    printf 'No CMake build found at %s. Configure and build OpenXRay first.\n' "$build_dir" >&2
    exit 1
fi
if ! grep -q '^BUILD_SHARED_LIBS:BOOL=OFF$' "$cache"; then
    printf 'Configure the build with -DBUILD_SHARED_LIBS=OFF for this package.\n' >&2
    exit 1
fi
fpv_lib=$(sed -n 's/^XRAY_LIBFPV_LIBRARY:FILEPATH=//p' "$cache")
if [[ -z "$fpv_lib" || ! -f "$fpv_lib" ]]; then
    printf 'Built libfpv not found in the CMake cache; reconfigure the build.\n' >&2
    exit 1
fi

cmake --build "$build_dir" --parallel "${BUILD_JOBS:-4}"
stage_dir=$(mktemp -d "${TMPDIR:-/tmp}/stalker-fpv-appimage.XXXXXXXX")
appdir="$stage_dir/AppDir"
DESTDIR="$appdir" cmake --install "$build_dir" --prefix /usr

mkdir -p "$appdir/usr/lib" "$appdir/usr/share/doc/stalker-fpv" "$repo_dir/dist"
bindir=$(sed -n 's/^CMAKE_INSTALL_BINDIR:[^=]*=//p' "$cache")
if [[ "$bindir" == /* ]]; then
    installed_exe="$appdir$bindir/xr_3da"
else
    installed_exe="$appdir/usr/$bindir/xr_3da"
fi
if [[ ! -f "$installed_exe" ]]; then
    printf 'Installed executable not found: %s\n' "$installed_exe" >&2
    exit 1
fi
mkdir -p "$appdir/usr/bin"
if [[ "$installed_exe" != "$appdir/usr/bin/xr_3da" ]]; then
    mv -- "$installed_exe" "$appdir/usr/bin/xr_3da"
fi
cp -L -- "$fpv_lib" "$appdir/usr/lib/libfpv.so.0"
cp -- "$repo_dir/License.txt" "$appdir/usr/share/doc/stalker-fpv/OpenXRay.LICENSE.txt"
fpv_root=$(sed -n 's/^XRAY_LIBFPV_ROOT:PATH=//p' "$cache")
cp -- "$fpv_root/LICENSE" "$appdir/usr/share/doc/stalker-fpv/libfpv.LICENSE.txt"

if [[ ${STAGE_ONLY:-0} == 1 ]]; then
    printf '\nStaged AppDir: %s\n' "$appdir"
    exit 0
fi

output=${APPIMAGE_OUTPUT:-"$repo_dir/dist/stalker-fpv-linux-x86_64.AppImage"}
if [[ -e "$output" ]]; then
    printf 'Refusing to overwrite %s. Move it aside first.\n' "$output" >&2
    exit 1
fi
LDAI_OUTPUT="$output" APPIMAGE_EXTRACT_AND_RUN=1 LD_LIBRARY_PATH="$appdir/usr/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" "$linuxdeploy" \
    --appdir "$appdir" \
    --executable "$appdir/usr/bin/xr_3da" \
    --library "$appdir/usr/lib/libfpv.so.0" \
    --custom-apprun "$repo_dir/misc/linux/AppRun" \
    --desktop-file "$appdir/usr/share/applications/openxray_cop.desktop" \
    --icon-file "$appdir/usr/share/icons/hicolor/64x64/apps/openxray_cop.png" \
    --output appimage

printf '\nAppImage: %s\nStaging files: %s\n' "$output" "$stage_dir"
