#!/usr/bin/env bash
# Reproducible Apple Silicon/macOS 14 build using isolated dependencies.
# Prepared source archives and official Qt live under the supplied root.
set -euo pipefail
root="${1:?usage: build_macos14.sh /absolute/build-root}"
repo_root="$(cd "$(dirname "$0")/.." && pwd)"
prefix="${root}/prefix-sdk14"
app_build="${SOFTLOAF_APP_BUILD_DIR:-${root}/app-build-06}"
if [[ "${root}" != /* || "${root}" == *" "* || "$(uname -m)" != arm64 ]]; then
  echo "Use an absolute build root without spaces on an Apple Silicon Mac." >&2
  exit 2
fi
export PATH="${root}/venv/bin:$PATH"
qt="${root}/Qt/${SOFTLOAF_QT_VERSION:-6.10.2}/macos"
if [[ ! -x "${qt}/bin/macdeployqt" || ! -d "${qt}/lib/cmake/Qt6SerialPort" ]]; then
  echo "Run prepare_macos14.sh first to install Qt with QtSerialPort." >&2
  exit 2
fi
sdk="${SOFTLOAF_MACOS_SDK:-$(xcrun --sdk macosx --show-sdk-path)}"
if [[ ! -d "${sdk}/System/Library/Frameworks/AppKit.framework" ]]; then
  echo "Missing macOS SDK. Install Apple Command Line Tools via xcode-select --install." >&2
  exit 2
fi
echo "Building for macOS 14 arm64 with ${sdk} and ${qt}"
export SDKROOT="${sdk}"
export MACOSX_DEPLOYMENT_TARGET=14.0
export PKG_CONFIG_LIBDIR="${prefix}/lib/pkgconfig:${prefix}/share/pkgconfig"
export PKG_CONFIG_PATH="${PKG_CONFIG_LIBDIR}"
export CMAKE_BUILD_PARALLEL_LEVEL="${CMAKE_BUILD_PARALLEL_LEVEL:-8}"
mkdir -p "${prefix}" "${root}/logs"
trap 'echo "Build failed. Check ${root}/logs/ for the failing stage." >&2' ERR
common=(-G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_DEPLOYMENT_TARGET=14.0
  -DCMAKE_OSX_SYSROOT="${sdk}"
  -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_C_COMPILER=/usr/bin/clang
  -DCMAKE_CXX_COMPILER=/usr/bin/clang++ -DCMAKE_INSTALL_PREFIX="${prefix}"
  "-DCMAKE_IGNORE_PREFIX_PATH=/opt/homebrew;/usr/local"
  -DCMAKE_PREFIX_PATH="${prefix}")
build_dep() {
  local name="$1" source="$2"
  shift 2
  cmake -S "${root}/deps-src/${source}" -B "${root}/deps-build-sdk14/${name}" "${common[@]}" "$@"
  cmake --build "${root}/deps-build-sdk14/${name}"
  cmake --install "${root}/deps-build-sdk14/${name}"
}
build_dep jpeg libjpeg-turbo-3.2.0 -DENABLE_SHARED=ON -DENABLE_STATIC=OFF \
  -DWITH_TURBOJPEG=OFF -DWITH_TOOLS=OFF -DWITH_TESTS=OFF > "${root}/logs/jpeg.log" 2>&1 &
jpeg_pid=$!
build_dep lcms lcms2-2.19.1 -DLCMS2_BUILD_SHARED=ON -DLCMS2_BUILD_STATIC=OFF \
  -DLCMS2_BUILD_TOOLS=OFF -DLCMS2_BUILD_TESTS=OFF > "${root}/logs/lcms.log" 2>&1 &
lcms_pid=$!
wait "${jpeg_pid}"
wait "${lcms_pid}"
echo "JPEG and LCMS ready"
build_dep webp libwebp-1.6.0 -DBUILD_SHARED_LIBS=ON \
  -DWEBP_BUILD_ANIM_UTILS=OFF -DWEBP_BUILD_CWEBP=OFF -DWEBP_BUILD_DWEBP=OFF \
  -DWEBP_BUILD_GIF2WEBP=OFF -DWEBP_BUILD_IMG2WEBP=OFF -DWEBP_BUILD_VWEBP=OFF \
  -DWEBP_BUILD_WEBPINFO=OFF -DWEBP_BUILD_WEBPMUX=OFF -DWEBP_BUILD_EXTRAS=OFF \
  > "${root}/logs/webp.log" 2>&1 &
webp_pid=$!
build_dep xz xz-5.8.3 -DBUILD_SHARED_LIBS=ON -DBUILD_TESTING=OFF -DXZ_NLS=OFF \
  -DXZ_TOOL_XZ=OFF -DXZ_TOOL_XZDEC=OFF -DXZ_TOOL_LZMADEC=OFF -DXZ_TOOL_LZMAINFO=OFF \
  > "${root}/logs/xz.log" 2>&1 &
xz_pid=$!
build_dep zstd zstd-1.5.7/build/cmake -DZSTD_BUILD_SHARED=ON -DZSTD_BUILD_STATIC=OFF \
  -DZSTD_BUILD_PROGRAMS=OFF -DZSTD_BUILD_TESTS=OFF \
  > "${root}/logs/zstd.log" 2>&1 &
zstd_pid=$!
wait "${webp_pid}"
wait "${xz_pid}"
wait "${zstd_pid}"
echo "Additional TIFF codecs ready"
build_dep tiff tiff-4.7.2 -DBUILD_SHARED_LIBS=ON -Dtiff-static=OFF \
  -Dtiff-tools=OFF -Dtiff-tests=OFF -Dtiff-contrib=OFF -Dtiff-docs=OFF \
  -Dtiff-install=ON -Dtiff-cxx=OFF -Djpeg=ON -Dzlib=ON \
  -Dlibdeflate=OFF -Dzstd=ON -Dwebp=ON -Dlzma=ON -Dlerc=OFF -Djbig=OFF \
  > "${root}/logs/tiff.log" 2>&1 &
tiff_pid=$!
(
  mkdir -p "${root}/deps-build-sdk14/libraw-0.22.3"
  cd "${root}/deps-build-sdk14/libraw-0.22.3"
  # Use the same X2D four-shot decoder as Windows without modifying the
  # checksum-verified upstream source tree.
  if [[ ! -d source ]]; then
    cp -R "${root}/deps-src/LibRaw-0.22.3" source
  fi
  decoder=src/decoders/load_mfbacks.cpp
  if ! cmp -s "${repo_root}/third_party/libraw/${decoder}" "source/${decoder}"; then
    cp "${repo_root}/third_party/libraw/${decoder}" "source/${decoder}"
  fi
  export CC=/usr/bin/clang CXX=/usr/bin/clang++
  export CFLAGS="-O2 -arch arm64 -mmacosx-version-min=14.0 -isysroot ${sdk}"
  export CXXFLAGS="${CFLAGS}"
  export CPPFLAGS="-I${prefix}/include"
  export LDFLAGS="-arch arm64 -mmacosx-version-min=14.0 -isysroot ${sdk} -L${prefix}/lib"
  export LCMS2_CFLAGS="-I${prefix}/include" LCMS2_LIBS="-L${prefix}/lib -llcms2"
  export ZLIB_CFLAGS="-I${sdk}/usr/include" ZLIB_LIBS="-lz"
  "${PWD}/source/configure" --prefix="${prefix}" \
    --disable-static --disable-examples --disable-openmp --enable-jpeg --enable-zlib --enable-lcms
  make -j"${CMAKE_BUILD_PARALLEL_LEVEL}"
  make install
) > "${root}/logs/libraw.log" 2>&1 &
raw_pid=$!
wait "${tiff_pid}"
wait "${raw_pid}"
echo "TIFF and LibRaw ready"
build_dep opencv opencv-5.0.0 -DBUILD_LIST=core,imgproc,imgcodecs,geometry \
  -DBUILD_SHARED_LIBS=ON -DBUILD_TESTS=OFF -DBUILD_PERF_TESTS=OFF \
  -DBUILD_EXAMPLES=OFF -DBUILD_opencv_apps=OFF -DBUILD_JAVA=OFF \
  -DBUILD_opencv_python2=OFF -DBUILD_opencv_python3=OFF \
  -DWITH_TBB=OFF -DWITH_OPENMP=OFF -DWITH_LAPACK=OFF -DWITH_EIGEN=OFF \
  -DWITH_AVIF=OFF -DWITH_FFMPEG=OFF -DWITH_GSTREAMER=OFF -DWITH_VTK=OFF \
  -DBUILD_JPEG=OFF -DJPEG_LIBRARY="${prefix}/lib/libjpeg.dylib" -DJPEG_INCLUDE_DIR="${prefix}/include" \
  -DBUILD_TIFF=OFF -DTIFF_LIBRARY="${prefix}/lib/libtiff.dylib" -DTIFF_INCLUDE_DIR="${prefix}/include" \
  -DBUILD_ZLIB=ON -DBUILD_PNG=ON -DBUILD_WEBP=OFF -DBUILD_OPENJPEG=ON \
  -DBUILD_OPENEXR=ON -DWITH_JPEGXL=OFF -DWITH_ITT=OFF \
  -DWITH_KLEIDICV=OFF -DWITH_UNIFONT=OFF > "${root}/logs/opencv.log" 2>&1
echo "OpenCV ready"
cmake -S "${repo_root}" -B "${app_build}" "${common[@]}" \
  "-DCMAKE_PREFIX_PATH=${qt};${prefix}" \
  -DTRICHROME_BUNDLED_LIBRAW=OFF -DSOFTLOAF_TRICHROME_BUILD_TESTS=ON -DSOFTLOAF_TRICHROME_BUILD_TOOLS=OFF \
  > "${root}/logs/app-configure.log" 2>&1
cmake --build "${app_build}" > "${root}/logs/app-build.log" 2>&1
echo "Application ready"
mkdir -p "${root}/test-tmp"
TMPDIR="${root}/test-tmp" ctest --test-dir "${app_build}" --output-on-failure | tee "${root}/logs/ctest.log"
if [[ "${SOFTLOAF_SKIP_PACKAGE:-0}" == 1 ]]; then
  exit 0
fi
SOFTLOAF_MACDEPLOYQT="${qt}/bin/macdeployqt" SOFTLOAF_DEPS_SRC="${root}/deps-src" \
  bash "${repo_root}/tools/package_macos_dmg.sh" "${app_build}" \
  2>&1 | tee "${root}/logs/package.log"
