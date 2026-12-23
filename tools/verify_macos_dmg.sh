#!/usr/bin/env bash
# Test the actual drag-install path, using a disposable copy outside /Applications.
set -euo pipefail
dmg="${1:?usage: verify_macos_dmg.sh image.dmg new-screenshot-directory}"
screens="${2:?provide a new directory for screenshots}"
python="${SOFTLOAF_DMG_PYTHON:-python3}"
repo="$(cd "$(dirname "$0")/.." && pwd)"
if [[ ! -f "$dmg" || -e "$screens" ]]; then
  echo "Expected a disk image and a new screenshot directory." >&2
  exit 2
fi
hdiutil verify "$dmg"
work="$(mktemp -d "${TMPDIR:-/tmp}/TrichromeVerify.XXXXXXXX")"
mkdir -p "$work/mount" "$work/本地 安装"
hdiutil attach -readonly -nobrowse -mountpoint "$work/mount" "$dmg"
trap 'hdiutil detach "$work/mount"' EXIT
test -L "$work/mount/Applications"
test -s "$work/mount/安装说明 · Install.html"
app="$work/本地 安装/Trichrome Lab.app"
ditto "$work/mount/Trichrome Lab.app" "$app"
hdiutil detach "$work/mount"
trap - EXIT
codesign --verify --strict --deep "$app"
"$python" "$repo/tools/check_macos_compatibility.py" "$app"
version="$(plutil -extract CFBundleShortVersionString raw "$app/Contents/Info.plist")"
if [[ "${SOFTLOAF_TRICHROME_VERSION:-$version}" != "$version" ]]; then
  echo "Expected Trichrome Lab $SOFTLOAF_TRICHROME_VERSION, found $version in the disk image." >&2
  exit 2
fi
echo "Verifying Trichrome Lab $version"
unset DYLD_LIBRARY_PATH DYLD_FRAMEWORK_PATH QT_PLUGIN_PATH QML_IMPORT_PATH QML2_IMPORT_PATH QT_QUICK_BACKEND
export QT_QPA_PLATFORM=cocoa QSG_INFO=1
exe="$app/Contents/MacOS/Trichrome Lab"
"$python" "$repo/tests/studio_workflow.py" "$exe" layout --screenshots "$screens"
"$python" "$repo/tests/studio_workflow.py" "$exe" mix
if [[ "$version" != "0.5-test.4" && "$version" != "0.5-test.5" ]]; then
  "$exe" --studio-verify "$work/optics" optics "$work"
  "$python" "$repo/tests/studio_workflow.py" "$exe" compact --screenshots "$screens/compact"
  "$python" "$repo/tests/studio_workflow.py" "$exe" chartview --screenshots "$screens/chartview"
fi
# Use the full suite for 0.6 and later. Only the older test builds lack modes.
if [[ ! "$version" =~ ^0\.5-test\.[0-9](\.[0-9]+)?$ ]]; then
  modes=(titlebar filmnav flattri)
  if [[ "$version" != "0.5-test.10" ]]; then
    modes+=(profiles)
  fi
  for mode in "${modes[@]}"; do
    "$python" "$repo/tests/studio_workflow.py" "$exe" "$mode" --screenshots "$screens/$mode"
  done
fi
for mode in lightguide lightsim; do
  mkdir "$work/$mode"
  "$exe" --studio-verify "$work/$mode" "$mode" "$work/$mode"
done
# test.5 added the camera and capture steps plus the separate device window.
shots=(modes mono capture intent guide air delivery device)
if [[ "$version" == "0.5-test.4" ]]; then
  shots=(modes guide air delivery)
fi
# The updated 0.6 guide captures RGB mix separately. Earlier 0.6 builds
# share the version number, but do not produce this additional screenshot.
if [[ -f "$work/lightguide/studio-panel.png" ]]; then
  shots+=(panel)
fi
for shot in "${shots[@]}"; do
  image="$work/lightguide/studio-$shot.png"
  if [[ ! -s "$image" ]]; then
    echo "Missing light guide screenshot: $image" >&2
    exit 1
  fi
  cp "$image" "$screens/"
done
echo "Verified copy at $app"
