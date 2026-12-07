#!/usr/bin/env bash
set -euo pipefail

DEST_DIR="${HOME}/Library/Audio/Plug-Ins/Components"
UID_NUM="$(id -u)"

echo "[MixingDoctor] Removing installed AUv2 components from ${DEST_DIR}..."
rm -rf "${DEST_DIR}/MIXING DOCTOR TRACK.component"
rm -rf "${DEST_DIR}/MIXING DOCTOR MASTER.component"

echo "[MixingDoctor] Cleaning stale AF_UNIX socket/lock directories..."
rm -rf "/tmp/md_${UID_NUM}"
rm -rf "${HOME}/Library/Caches/md"

if [[ "$(uname -s)" == "Darwin" ]]; then
  echo "[MixingDoctor] Refreshing AudioComponentRegistrar..."
  killall -9 AudioComponentRegistrar 2>/dev/null || true
fi

echo "[MixingDoctor] Uninstall complete."
