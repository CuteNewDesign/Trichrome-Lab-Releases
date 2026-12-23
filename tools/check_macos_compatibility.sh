#!/usr/bin/env bash
set -euo pipefail
repo_root="$(cd "$(dirname "$0")/.." && pwd)"
exec "${SOFTLOAF_DMG_PYTHON:-python3}" "${repo_root}/tools/check_macos_compatibility.py" "${1:-build/Trichrome Lab.app}"
