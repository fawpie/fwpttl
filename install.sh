#!/usr/bin/env bash
set -euo pipefail

REPO="fawpie/fwpttl"
INSTALL_DIR="/usr/local/bin"
BIN_PATH="${INSTALL_DIR}/fwpttl"

if [[ "${1:-}" == "--uninstall" || "${1:-}" == "uninstall" ]]; then
    if [[ $EUID -ne 0 ]]; then
        exec sudo "$0" "$@"
    fi
    if [[ -x "$BIN_PATH" ]]; then
        "$BIN_PATH" off >/dev/null 2>&1 || true
    fi
    rm -f "$BIN_PATH" /etc/sysctl.d/99-fwpttl.conf /etc/udev/rules.d/99-fwpttl.rules /var/lib/fwpttl/state
    rmdir /var/lib/fwpttl 2>/dev/null || true
    echo "[fwpttl] Uninstalled successfully."
    exit 0
fi

if [[ $EUID -ne 0 ]]; then
    exec sudo bash "$0" "$@"
fi

ARCH="$(uname -m)"
ASSET=""
case "$ARCH" in
    x86_64|amd64)  ASSET="fwpttl-linux-amd64" ;;
    aarch64|arm64) ASSET="fwpttl-linux-arm64" ;;
    *)             ASSET="" ;;
esac

TMP_DIR="$(mktemp -d)"
trap 'rm -rf "$TMP_DIR"' EXIT

DOWNLOADED=0
if [[ -n "$ASSET" ]]; then
    URL="https://github.com/${REPO}/releases/latest/download/${ASSET}"
    echo "[fwpttl] Downloading ${ASSET}..."
    if command -v curl >/dev/null 2>&1; then
        if curl -fsSL "$URL" -o "${TMP_DIR}/fwpttl"; then
            DOWNLOADED=1
        fi
    elif command -v wget >/dev/null 2>&1; then
        if wget -qO "${TMP_DIR}/fwpttl" "$URL"; then
            DOWNLOADED=1
        fi
    fi
fi

if [[ "$DOWNLOADED" -eq 0 ]]; then
    echo "[fwpttl] Prebuilt binary unavailable for ${ARCH}; building from source..."
    if ! command -v cc >/dev/null 2>&1 && ! command -v gcc >/dev/null 2>&1; then
        echo "[fwpttl] Error: no C compiler found (install gcc or clang)." >&2
        exit 1
    fi
    SRC_URL="https://raw.githubusercontent.com/${REPO}/main/src/main.c"
    if command -v curl >/dev/null 2>&1; then
        curl -fsSL "$SRC_URL" -o "${TMP_DIR}/main.c"
    elif command -v wget >/dev/null 2>&1; then
        wget -qO "${TMP_DIR}/main.c" "$SRC_URL"
    else
        echo "[fwpttl] Error: curl or wget is required." >&2
        exit 1
    fi
    COMPILER="$(command -v gcc || command -v cc)"
    "$COMPILER" -O2 -Wall -Wextra -std=c11 -o "${TMP_DIR}/fwpttl" "${TMP_DIR}/main.c"
fi

install -d "$INSTALL_DIR"
install -m 0755 "${TMP_DIR}/fwpttl" "$BIN_PATH"

echo "[fwpttl] Installed to ${BIN_PATH}"
echo "[fwpttl] Run 'fwpttl' to toggle TTL lock on/off."
