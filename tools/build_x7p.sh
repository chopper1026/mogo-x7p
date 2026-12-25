#!/usr/bin/env bash
# Build only. This script neither opens a device nor writes a flash volume.
set -e
cd "$(dirname "$0")/.."
out=outputs
if [[ "${X7P_PUBLIC_OTA:-}" == "1" ]]; then
    out=outputs/public-build
elif [[ -n "${X7P_LAB_PROFILE:-}" ]]; then
    umask 077
    out=outputs/x7p-lab
    mkdir -p "$out"
fi
source SiFli-SDK/export.sh
python tools/check_x7p.py --source-only
build_x7p_images() {
    python -m SCons -C project --board=sf32lb57-epd-gyd7n6_hcpu \
    --board_search_path=../boards RELEASE_ENV=none -j"${JOBS:-8}"
}
build_x7p_images
if ! python -c 'import sys; sys.path.insert(0, "tools"); from package_dfu import DEFAULT_BUILD, binding_matches; sys.exit(not binding_matches(DEFAULT_BUILD))'; then
    build_x7p_images
fi
python tools/check_x7p.py --bundle "$out/mogo-x7p-$(cat VERSION)-engineering.zip"
