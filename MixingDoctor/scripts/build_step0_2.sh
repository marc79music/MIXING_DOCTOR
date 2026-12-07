#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${ROOT_DIR}/build"
ENABLE_JUCE="${MD_ENABLE_JUCE:-OFF}"

echo "[MixingDoctor] Configuring CMake Step 0.2 (MD_ENABLE_JUCE=${ENABLE_JUCE})..."
cmake -S "${ROOT_DIR}" -B "${BUILD_DIR}" \
  -DCMAKE_BUILD_TYPE=Release \
  -DMD_ENABLE_JUCE="${ENABLE_JUCE}" \
  -DMD_BUILD_TESTS=ON

echo "[MixingDoctor] Building MixingDoctorCore and Step 0.2 test suite..."
cmake --build "${BUILD_DIR}" --parallel

echo "[MixingDoctor] Running CTest..."
ctest --test-dir "${BUILD_DIR}" --output-on-failure
