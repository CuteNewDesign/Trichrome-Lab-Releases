#!/usr/bin/env bash
# Prepare pinned, checksum-verified sources plus the official Qt SDK.
set -euo pipefail
root="${1:?usage: prepare_macos14.sh /absolute/build-root-without-spaces}"
if [[ "${root}" != /* || "${root}" == *" "* || "$(uname -m)" != "arm64" ]]; then
  echo "Use an absolute path without spaces on an Apple Silicon Mac." >&2
  exit 2
fi
mkdir -p "${root}/downloads" "${root}/deps-src" "${root}/logs"
cd "${root}"
export PATH="${root}/venv/bin:$PATH"
if [[ "${SOFTLOAF_SOURCES_ONLY:-0}" != 1 && ! -x "${root}/venv/bin/python" ]]; then
  if ! "${PYTHON:-python3}" -c 'import sys; sys.exit(sys.version_info < (3, 10))'; then
    echo "Set PYTHON to a Python 3.10+ interpreter with venv and pip." >&2
    exit 2
  fi
  "${PYTHON:-python3}" -m venv "${root}/venv"
fi
pids=()
fetch() {
  fetch_source "$@" > "${root}/logs/download-$1.log" 2>&1 &
  pids+=("$!")
}
fetch_source() {
  local name="$1" directory="$2" sha="$3" url="$4"
  local archive="${root}/downloads/${name}.tar.gz"
  if [[ ! -f "${archive}" ]]; then
    local partial
    partial="$(mktemp "${archive}.XXXXXX")"
    echo "Fetching ${name}"
    if ! "${PYTHON:-python3}" - "${url}" "${partial}" <<'FETCH'
import shutil
import sys
import urllib.request
with urllib.request.urlopen(sys.argv[1], timeout=45) as response, open(sys.argv[2], "wb") as archive:
    shutil.copyfileobj(response, archive)
FETCH
    then
      curl --silent --show-error --fail --location --retry 2 --connect-timeout 20 --max-time 600 "${url}" -o "${partial}"
    fi
    if [[ "$(shasum -a 256 "${partial}" | awk '{print $1}')" != "${sha}" ]]; then
      echo "Checksum mismatch: ${partial}" >&2
      exit 1
    fi
    mv "${partial}" "${archive}"
  fi
  if [[ "$(shasum -a 256 "${archive}" | awk '{print $1}')" != "${sha}" ]]; then
    echo "Checksum mismatch: ${archive}" >&2
    exit 1
  fi
  if [[ ! -d "${root}/deps-src/${directory}" ]]; then
    local unpack
    unpack="$(mktemp -d "${root}/deps-src/.extract-XXXXXX")"
    tar -xzf "${archive}" -C "${unpack}"
    if [[ ! -d "${root}/deps-src/${directory}" ]]; then
      mv "${unpack}/${directory}" "${root}/deps-src/"
      rmdir "${unpack}"
    fi
  fi
}
fetch webp libwebp-1.6.0 \
  e4ab7009bf0629fd11982d4c2aa83964cf244cffba7347ecd39019a9e38c4564 \
  https://storage.googleapis.com/downloads.webmproject.org/releases/webp/libwebp-1.6.0.tar.gz
fetch xz xz-5.8.3 \
  3d3a1b973af218114f4f889bbaa2f4c037deaae0c8e815eec381c3d546b974a0 \
  https://github.com/tukaani-project/xz/releases/download/v5.8.3/xz-5.8.3.tar.gz
fetch zstd zstd-1.5.7 \
  37d7284556b20954e56e1ca85b80226768902e2edabd3b649e9e72c0c9012ee3 \
  https://codeload.github.com/facebook/zstd/tar.gz/refs/tags/v1.5.7
fetch jpeg libjpeg-turbo-3.2.0 \
  6f30092cef9fb839779646608f4ee14ae3cbac989c47fa05e841b0841f09878e \
  https://github.com/libjpeg-turbo/libjpeg-turbo/releases/download/3.2.0/libjpeg-turbo-3.2.0.tar.gz
fetch lcms lcms2-2.19.1 \
  bfc54f7bab59fbc921012014a8032e4cba4abd46db47d46b76416a8c0b2815c8 \
  https://downloads.sourceforge.net/project/lcms/lcms/2.19.1/lcms2-2.19.1.tar.gz
fetch tiff tiff-4.7.2 \
  672bd7d10aee4606171afb864f3570b83340f6a33e2c186dc0512f7145ffdf6a \
  https://download.osgeo.org/libtiff/tiff-4.7.2.tar.gz
fetch libraw-0.22.3 LibRaw-0.22.3 \
  789f3c33466210a1a0907f747a97c715d21bbf4af712f257fcbbd90111b227e4 \
  https://www.libraw.org/data/LibRaw-0.22.3.tar.gz
fetch opencv opencv-5.0.0 \
  b0528f5a1d379d59d4701cb28c36e22214cc51cf64594e5b56f2d3e6c0233095 \
  https://codeload.github.com/opencv/opencv/tar.gz/refs/tags/5.0.0
prepare_qt() {
  local version="${SOFTLOAF_QT_VERSION:-6.10.2}"
  local qt="${root}/Qt/${version}/macos"
  if [[ ! -x "${root}/venv/bin/aqt" || ! -x "${root}/venv/bin/cmake" || ! -x "${root}/venv/bin/ninja" || ! -x "${root}/venv/bin/pkg-config" ]]; then
    "${root}/venv/bin/python" -m pip install --disable-pip-version-check 'cmake==3.31.10' ninja==1.13.2 aqtinstall==3.3.0 pkgconf==3.0.7.post0
  fi
  if [[ ! -x "${qt}/bin/macdeployqt" || ! -d "${qt}/lib/cmake/Qt6SerialPort" ]]; then
    "${root}/venv/bin/aqt" install-qt mac desktop "${version}" clang_64 \
      -O "${root}/Qt" -m qtimageformats qtserialport qtshadertools
  fi
}
if [[ "${SOFTLOAF_SOURCES_ONLY:-0}" != 1 ]]; then
  prepare_qt > "${root}/logs/download-qt.log" 2>&1 &
  pids+=("$!")
fi
failed=0
for pid in "${pids[@]}"; do
  wait "$pid" || failed=1
done
if [[ "$failed" != 0 ]]; then
  echo "Preparation failed. See ${root}/logs/download-*.log" >&2
  tail -n 6 "${root}"/logs/download-*.log >&2
  exit 1
fi
echo "Prepared: ${root}"
