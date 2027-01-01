#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Simon Kretschmer
#
# Export flashable GitHub Release binaries for art2dmx.
# Reads the release version from ./version.txt (which ESP-IDF also embeds into
# the firmware image as PROJECT_VER).
#
# Usage:
#   ./tools/export_release.sh              # Build (incremental) + export release/
#   ./tools/export_release.sh --no-build   # Export using existing build/ without rebuilding

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"
cd "${REPO_ROOT}"

DO_BUILD=1
BUILD_DIR="build"
SDKCONFIG_FILE="sdkconfig"
OUT_DIR="release"

while [[ $# -gt 0 ]]; do
    case "$1" in
        --no-build)
            DO_BUILD=0
            shift
            ;;
        -B|--build-dir)
            BUILD_DIR="$2"
            shift 2
            ;;
        -o|--out-dir)
            OUT_DIR="$2"
            shift 2
            ;;
        -h|--help)
            sed -n '2,12p' "$0"
            exit 0
            ;;
        *)
            echo "Unknown argument: $1" >&2
            exit 1
            ;;
    esac
done

# 1. Read version from version.txt
if [[ ! -f "${REPO_ROOT}/version.txt" ]]; then
    echo "Error: ${REPO_ROOT}/version.txt not found." >&2
    exit 1
fi
RAW_VER="$(tr -d ' \t\r\n' < "${REPO_ROOT}/version.txt")"
if [[ -z "${RAW_VER}" ]]; then
    echo "Error: version.txt is empty." >&2
    exit 1
fi
VER_TAG="v${RAW_VER#v}"

# 2. Resolve idf.py command (works inside activated shell or devcontainer)
if command -v idf.py >/dev/null 2>&1; then
    IDF_CMD=(idf.py)
elif [[ -x /opt/esp/entrypoint.sh ]]; then
    IDF_CMD=(/opt/esp/entrypoint.sh idf.py)
else
    echo "Error: idf.py not found in PATH and /opt/esp/entrypoint.sh is unavailable." >&2
    exit 1
fi

# 3. Detect board name & chip from sdkconfig
BOARD_SLUG="unknown"
CHIP="esp32s3"
if [[ -f "${SDKCONFIG_FILE}" ]]; then
    if grep -q '^CONFIG_ART2DMX_BOARD_GUITION_4848S040=y' "${SDKCONFIG_FILE}"; then
        BOARD_SLUG="guition-4848s040"
    fi
    DETECTED_CHIP="$(sed -n 's/^CONFIG_IDF_TARGET="\(.*\)"/\1/p' "${SDKCONFIG_FILE}" | head -n 1)"
    if [[ -n "${DETECTED_CHIP}" ]]; then
        CHIP="${DETECTED_CHIP}"
    fi
fi

# 4. Export release binaries (absolute path required because idf.py merge-bin runs inside build/)
mkdir -p "${OUT_DIR}"
OUT_ABS="$(cd "${OUT_DIR}" && pwd)"
PREFIX="art2dmx-${BOARD_SLUG}-${VER_TAG}"
MERGED_BIN="${OUT_ABS}/${PREFIX}-merged.bin"
APP_BIN="${OUT_ABS}/${PREFIX}-app.bin"
SUMS_FILE="${OUT_ABS}/SHA256SUMS.txt"

echo "==> Building & exporting merged binary (${VER_TAG}): ${OUT_DIR}/${PREFIX}-merged.bin"
if [[ "${DO_BUILD}" -eq 1 ]] || [[ ! -f "${BUILD_DIR}/art2dmx.bin" ]]; then
    "${IDF_CMD[@]}" -B "${BUILD_DIR}" merge-bin -o "${MERGED_BIN}"
else
    (
        cd "${BUILD_DIR}"
        python3 -m esptool --chip "${CHIP}" merge-bin -o "${MERGED_BIN}" -f raw @flash_args
    )
fi

echo "==> Copying app-only binary: ${OUT_DIR}/${PREFIX}-app.bin"
cp "${BUILD_DIR}/art2dmx.bin" "${APP_BIN}"

echo "==> Generating ${OUT_DIR}/SHA256SUMS.txt"
(
    cd "${OUT_ABS}"
    sha256sum "${PREFIX}-merged.bin" "${PREFIX}-app.bin" > SHA256SUMS.txt
)

# Keep host ownership consistent if running as root inside devcontainer
if [[ "$(id -u)" -eq 0 ]] && [[ -f "${REPO_ROOT}/CMakeLists.txt" ]]; then
    chown -R --reference="${REPO_ROOT}/CMakeLists.txt" "${OUT_DIR}" 2>/dev/null || true
fi

echo ""
echo "Release files ready in ${OUT_DIR}/:"
ls -lh "${MERGED_BIN}" "${APP_BIN}" "${SUMS_FILE}"
echo ""
echo "Flash commands for GitHub Release Notes (${CHIP}):"
echo "  # Fresh install (bootloader + partition table + app, resets NVS):"
echo "  esptool --chip ${CHIP} -p /dev/ttyUSB0 -b 460800 write-flash --flash-mode dio --flash-size 16MB --flash-freq 80m 0x0 ${PREFIX}-merged.bin"
echo ""
echo "  # Firmware update only (keeps Wi-Fi settings & stored scenes):"
echo "  esptool --chip ${CHIP} -p /dev/ttyUSB0 -b 460800 write-flash --flash-mode dio --flash-size 16MB --flash-freq 80m 0x20000 ${PREFIX}-app.bin"
