#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${ROOT_DIR}/build"
OS_NAME="$(uname -s)"

if [[ "${OS_NAME}" == "Darwin" ]]; then
  ARCHES="${MD_OSX_ARCHITECTURES:-arm64}"
  echo "[MixingDoctor] Configuring Step 0.3 on macOS (${ARCHES}) with JUCE 9.0.6 + AUv2 plugins..."
  CMAKE_ARGS=(
    -S "${ROOT_DIR}"
    -B "${BUILD_DIR}"
    -DCMAKE_BUILD_TYPE=Release
    -DCMAKE_OSX_ARCHITECTURES="${ARCHES}"
    -DMD_ENABLE_JUCE=ON
    -DMD_BUILD_PLUGINS=ON
    -DMD_BUILD_TESTS=ON
  )
  if [[ -n "${MD_JUCE_PATH:-}" ]]; then
    CMAKE_ARGS+=("-DMD_JUCE_PATH=${MD_JUCE_PATH}")
  fi
  cmake "${CMAKE_ARGS[@]}"
else
  echo "[MixingDoctor] Non-macOS host (${OS_NAME}): building MixingDoctorCore and test suite (AUv2 plugins require macOS)."
  cmake -S "${ROOT_DIR}" -B "${BUILD_DIR}" \
    -DCMAKE_BUILD_TYPE=Release \
    -DMD_ENABLE_JUCE=OFF \
    -DMD_BUILD_PLUGINS=OFF \
    -DMD_BUILD_TESTS=ON
fi

echo "[MixingDoctor] Building targets..."
cmake --build "${BUILD_DIR}" --parallel

echo "[MixingDoctor] Running CTest suite..."
ctest --test-dir "${BUILD_DIR}" --output-on-failure

if [[ "${OS_NAME}" == "Darwin" ]]; then
  echo ""
  echo "[MixingDoctor] Built AUv2 bundles (verify non-empty Mach-O before installing):"
  find "${BUILD_DIR}/plugins" -maxdepth 4 -name "*.component" -print || true
  echo ""
  echo "Next step: run ./scripts/install_step0_3.sh to install and run auval."
fi
