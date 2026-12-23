#!/usr/bin/env bash
set -euo pipefail

build_dir="${1:-${SOFTLOAF_APP_BUILD_DIR:-build}}"
app_target="softloaf_trichrome_app"
identity="${SOFTLOAF_CODESIGN_IDENTITY:--}"
app_only="${SOFTLOAF_PACKAGE_APP_ONLY:-0}"
dmg_python="${SOFTLOAF_DMG_PYTHON:-python3}"
repo_root="$(cd "$(dirname "$0")/.." && pwd)"

if [[ ! -f "${build_dir}/CMakeCache.txt" ]]; then
  echo "package-macos: missing ${build_dir}/CMakeCache.txt" >&2
  exit 2
fi

deployment_target="$(awk -F= '/^CMAKE_OSX_DEPLOYMENT_TARGET:/{print $2}' "${build_dir}/CMakeCache.txt" | tail -1 || true)"
if [[ "${deployment_target}" != "14.0" ]]; then
  echo "package-macos: build must target macOS 14.0; got '${deployment_target:-unset}'" >&2
  echo "package-macos: use a fresh build directory with macOS 14-compatible dependencies" >&2
  exit 2
fi
if [[ "${SOFTLOAF_MACOS_MINOS_MAX:-14.0}" != "14.0" ]]; then
  echo "package-macos: refusing to relax the macOS 14.0 compatibility gate" >&2
  exit 2
fi

build_dir="$(cd "${build_dir}" && pwd -P)"
cmake --build "${build_dir}" --target "${app_target}"

source_app="${build_dir}/Trichrome Lab.app"
if [[ ! -d "${source_app}/Contents" ]]; then
  echo "package-macos: missing app bundle: ${source_app}" >&2
  exit 2
fi

# Leave the CMake bundle untouched. Deploying into it rewrites install names
# and can make subsequent builds use stale copies of the previous dependencies.
version="$(plutil -extract CFBundleShortVersionString raw "${source_app}/Contents/Info.plist")"
if [[ ! "${version}" =~ ^[0-9][0-9a-zA-Z.+_-]*$ || "${SOFTLOAF_TRICHROME_VERSION:-${version}}" != "${version}" ]]; then
  echo "package-macos: invalid or mismatching app version '${version}'" >&2
  exit 2
fi
dmg="${build_dir}/Trichrome-Lab-${version}-macOS-arm64.dmg"

if [[ -n "${SOFTLOAF_MACDEPLOYQT:-}" ]]; then
  macdeployqt="${SOFTLOAF_MACDEPLOYQT}"
else
  qt6_dir="$(awk -F= '/^Qt6_DIR:/{print $2}' "${build_dir}/CMakeCache.txt" | tail -1 || true)"
  macdeployqt=""
  if [[ -n "${qt6_dir}" ]]; then
    qt_prefix="$(cd "${qt6_dir}/../../.." && pwd)"
    for cand in \
      "${qt_prefix}/bin/macdeployqt" \
      "${qt_prefix}/tools/Qt6/bin/macdeployqt" \
      "${qt_prefix}"/*/tools/Qt6/bin/macdeployqt; do
      [[ -x "${cand}" ]] && { macdeployqt="${cand}"; break; }
    done
  fi
  if [[ -z "${macdeployqt}" ]] && command -v brew >/dev/null; then
    macdeployqt="$(brew --prefix qt)/bin/macdeployqt"
  fi
fi

if [[ ! -x "${macdeployqt}" ]]; then
  echo "package-macos: macdeployqt not found: ${macdeployqt}" >&2
  exit 2
fi

stage="$(mktemp -d "${build_dir}/packaged.XXXXXX")"
app="${stage}/${source_app##*/}"
echo "package-macos: staging ${app}"
ditto "${source_app}" "${app}"
plist="${app}/Contents/Info.plist"
if ! plutil -extract LSMinimumSystemVersion raw "${plist}" >/dev/null 2>&1; then
  plutil -insert LSMinimumSystemVersion -string "${deployment_target}" "${plist}"
fi

resources="${app}/Contents/Resources"
licenses="${resources}/licenses"
third="${repo_root}/third_party"
jxl="${third}/adobe_dng/libjxl"
mkdir -p "${resources}/charts" "${licenses}"
cp "${repo_root}"/charts/*.json "${resources}/charts/"
mkdir -p "${resources}/docs"
cp "${repo_root}/docs/MACOS14_BUILD_ZH.md" "${repo_root}/docs/LIGHT-CALIBRATION-ZH.md" "${resources}/docs/"
for doc in LICENSE SOURCE_ATTRIBUTION.md THIRD_PARTY_NOTICES.md docs/Trichrome-Lab-0.6-ZH.txt; do
  cp "${repo_root}/${doc}" "${resources}/"
done
cp "${third}/lensdb/COPYING.CC_BY-SA_3.0" "${licenses}/Lensfun-CC-BY-SA-3.0.txt"
cp "${third}/libraw/COPYRIGHT" "${licenses}/LibRaw-COPYRIGHT.txt"
cp "${third}/libraw/LICENSE.LGPL" "${licenses}/LibRaw-LGPL.txt"
cp "${third}/libraw/LICENSE.CDDL" "${licenses}/LibRaw-CDDL.txt"
cp "${third}/adobe_dng/LICENSE.txt" "${licenses}/Adobe-DNG-SDK.txt"
cp "${jxl}/LICENSE" "${licenses}/libjxl.txt"
cp "${jxl}/third_party/highway/LICENSE" "${licenses}/highway-apache.txt"
cp "${jxl}/third_party/highway/LICENSE-BSD3" "${licenses}/highway-bsd.txt"
cp "${jxl}/third_party/brotli/LICENSE" "${licenses}/brotli.txt"
cp "${jxl}/third_party/skcms/LICENSE" "${licenses}/skcms.txt"

# The pinned CMake distribution supplies the unmodified LGPLv3 text for Qt.
# The corresponding GPLv3 text is already in Resources/LICENSE.
cmake_root="$(sed -n 's/^CMAKE_ROOT:INTERNAL=//p' "${build_dir}/CMakeCache.txt")"
if [[ -n "${cmake_root}" && -f "${cmake_root}/Licenses/LGPLv3.txt" ]]; then
  cp "${cmake_root}/Licenses/LGPLv3.txt" "${licenses}/Qt-LGPLv3.txt"
else
  echo "package-macos: CMake did not supply LGPLv3.txt. Check Qt notices before distribution." >&2
fi

# Preserve upstream notices from the isolated macOS dependency build as well.
# An external SDK checkout can supply its own dependency source directory.
deps_src="${SOFTLOAF_DEPS_SRC:-${build_dir%/*}/deps-src}"
for dependency in "${deps_src}"/{LibRaw,libjpeg-turbo,lcms2,opencv,tiff,libwebp,xz,zstd}-*; do
  [[ -d "${dependency}" ]] || continue
  for notice in "${dependency}"/{LICENSE*,COPYING*,COPYRIGHT*,NOTICE*,README.ijg,PATENTS}; do
    [[ -f "${notice}" ]] || continue
    cp "${notice}" "${licenses}/${dependency##*/}-${notice##*/}"
  done
done

echo "package-macos: using macdeployqt: ${macdeployqt}"
"${macdeployqt}" "${app}" -verbose=1 -always-overwrite -appstore-compliant -qmldir="${repo_root}/qml"
# The Studio and light calibration QML files are compiled into the executable.
# Check the dynamic QML modules needed by both windows after macdeployqt.
for required in PlugIns/platforms/libqcocoa.dylib PlugIns/imageformats/libqsvg.dylib \
    Frameworks/QtSerialPort.framework Resources/charts/color_transmission_target24.json \
    Resources/qml/QtQuick/{Controls/Basic,Dialogs,Effects,Layouts,Shapes}/qmldir \
    Resources/qml/QtQuick/Shapes/libqmlshapesplugin.dylib \
    Frameworks/QtQuickShapes.framework/QtQuickShapes; do
  if [[ ! -e "${app}/Contents/${required}" ]]; then
    echo "package-macos: missing resource or runtime: ${required}" >&2
    exit 2
  fi
done

# Qt's generic deployment also brings optional external-database drivers.
# This app does not use them; keep SQLite and archive the external drivers
# outside the app instead of shipping unresolved dependencies on the Qt builder.
excluded_plugins="${stage}/excluded-qt-plugins"
mkdir "${excluded_plugins}"
for plugin_path in "${app}"/Contents/PlugIns/sqldrivers/*.dylib; do
  [[ -f "${plugin_path}" && "${plugin_path##*/}" != libqsqlite.dylib ]] || continue
  mv "${plugin_path}" "${excluded_plugins}/"
done

# Process only real Mach-O files. Qt bundles also contain hundreds of assets,
# symlinks and QML sources, which must not be sent to lipo or codesign.
binaries="${stage}/mach-o.list"
"${dmg_python}" "${repo_root}/tools/check_macos_compatibility.py" --list0 "${app}" > "${binaries}"
frameworks="${app}/Contents/Frameworks"
executable="${app}/Contents/MacOS/$(plutil -extract CFBundleExecutable raw "${plist}")"
prefix="${SOFTLOAF_DEPS_PREFIX:-$(awk -F= '/^CMAKE_INSTALL_PREFIX:/{print $2}' "${build_dir}/CMakeCache.txt")}"
queue=()
while IFS= read -r -d '' binary; do
  queue+=("${binary}")
done < "${binaries}"
echo "package-macos: thinning binaries and repairing bundled dylib linkage"
for ((index=0; index < ${#queue[@]}; index++)); do
  binary="${queue[index]}"
  if [[ "$(lipo -archs "${binary}")" != "arm64" ]]; then
    thin="$(mktemp "${stage}/arm64.XXXXXX")"
    lipo "${binary}" -thin arm64 -output "${thin}"
    chmod 755 "${thin}"
    mv "${thin}" "${binary}"
  fi

  # Preserve spaces in paths. Remove development prefixes from the runpath
  # stack even when a bundled copy exists, so loading does not depend on Qt
  # or Homebrew being installed on the user's computer.
  changes=()
  if [[ "${binary%/*}" == "${frameworks}" && "${binary}" == *.dylib ]]; then
    changes+=(-id "@rpath/${binary##*/}")
  fi
  has_frameworks=0
  otool -l "${binary}" | awk '
    $1 == "cmd" { kind = $2; next }
    (kind == "LC_RPATH" && $1 == "path") ||
    (kind ~ /^LC_(LOAD|LOAD_WEAK|REEXPORT|LOAD_UPWARD)_DYLIB$/ && $1 == "name") {
      sub(/^[[:space:]]+[^[:space:]]+[[:space:]]+/, "")
      sub(/ \(offset [[:digit:]]+\)$/, "")
      print kind, $0
    }' > "${stage}/load-commands"
  while read -r kind name; do
    if [[ "${kind}" == LC_RPATH ]]; then
      case "${name}" in
        @executable_path/../Frameworks) has_frameworks=1 ;;
        @loader_path|/usr/lib/*|/System/Library/*) ;;
        *) changes+=(-delete_rpath "${name}") ;;
      esac
      continue
    fi
    case "${name}" in
      /usr/lib/*|/System/Library/*) continue ;;
      *.framework/*)
        relative="${name%/*.framework/*}"
        relative="${name#"${relative}/"}"
        ;;
      *.dylib)
        relative="${name##*/}"
        # macdeployqt may miss indirectly linked codecs. Resolve these only
        # against the chosen dependency prefix, then audit their own imports.
        if [[ -n "${prefix}" && ! -e "${frameworks}/${relative}" && -f "${prefix}/lib/${relative}" ]]; then
          cp -L "${prefix}/lib/${relative}" "${frameworks}/${relative}"
          chmod u+w "${frameworks}/${relative}"
          queue+=("${frameworks}/${relative}")
        fi
        ;;
      *) continue ;;
    esac
    if [[ -f "${frameworks}/${relative}" && "${name}" != "@rpath/${relative}" ]]; then
      changes+=(-change "${name}" "@rpath/${relative}")
    fi
  done < "${stage}/load-commands"
  if [[ "${binary}" == "${executable}" && "${has_frameworks}" == 0 ]]; then
    changes+=(-add_rpath "@executable_path/../Frameworks")
  fi
  if (( ${#changes[@]} )); then
    install_name_tool "${changes[@]}" "${binary}"
  fi
done

sign_args=(--force --sign "${identity}")
if [[ "${identity}" != "-" ]]; then
  sign_args+=(--options runtime --timestamp)
fi

codesign_retry() {
  local attempt
  for attempt in 1 2 3; do
    if codesign "$@"; then
      return 0
    fi
    sleep $((attempt * 5))
  done
  return 1
}

# Sign nested code before sealing each framework's Resources and the app.
for binary in "${queue[@]}"; do
  [[ "${binary}" == "${executable}" ]] && continue
  if [[ "${binary}" == *.framework/Versions/*/* && "${binary}" == *"/${binary##*/}.framework/Versions/"* ]]; then
    continue
  fi
  codesign_retry "${sign_args[@]}" "${binary}"
done
while IFS= read -r -d '' framework; do
  codesign_retry "${sign_args[@]}" "${framework}"
done < <(find "${frameworks}" -depth -type d -name '*.framework' -print0)

codesign_retry "${sign_args[@]}" "${app}"
codesign --verify --deep --strict --verbose=2 "${app}"
bash "${repo_root}/tools/check_macos_compatibility.sh" "${app}"

echo "package-macos: verified app: ${app}"
if [[ "${app_only}" == "1" ]]; then
  exit 0
fi

if [[ -e "${dmg}" ]]; then
  echo "package-macos: refusing to overwrite existing DMG: ${dmg}" >&2
  exit 2
fi
"${dmg_python}" "${repo_root}/tools/create_install_dmg.py" "${app}" "${dmg}" "${version}"
hdiutil verify "${dmg}"

if [[ "${identity}" != "-" ]]; then
  codesign_retry --force --sign "${identity}" --timestamp "${dmg}"
  codesign --verify --verbose=2 "${dmg}"
fi

shasum -a 256 "${dmg}" | tee "${dmg}.sha256"
echo "package-macos: ${dmg}"
