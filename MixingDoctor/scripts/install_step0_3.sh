#!/usr/bin/env bash
# Transactional AUv2 installer for MIXING DOCTOR (Phase 0.3.1).
# Bash 3.2 compatible (macOS default /bin/bash).
#
# Exit codes:
#   0 : Installed, code-signed, and validated via auval.
#   1 : Error (rolled back to verified pre-install state if transaction active).
#   2 : INSTALLED — AU VALIDATION NOT PERFORMED (auval not available; backups preserved).
set -euo pipefail

if [[ "$(uname -s)" != "Darwin" ]]; then
  echo "[MixingDoctor] ERROR: install_step0_3.sh must be run on macOS." >&2
  exit 1
fi

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${ROOT_DIR}/build"
DEST_DIR="${HOME}/Library/Audio/Plug-Ins/Components"
BACKUP_ROOT="${HOME}/Library/Audio/Plug-Ins/MixingDoctor-Backups"
TIMESTAMP="$(date +%Y%m%d-%H%M%S)"
BACKUP_DIR="${BACKUP_ROOT}/${TIMESTAMP}-$$"

TRACK_NAME="MIXING DOCTOR TRACK.component"
MASTER_NAME="MIXING DOCTOR MASTER.component"
TRACK_EXEC="Contents/MacOS/MIXING DOCTOR TRACK"
MASTER_EXEC="Contents/MacOS/MIXING DOCTOR MASTER"

TRACK_DEST="${DEST_DIR}/${TRACK_NAME}"
MASTER_DEST="${DEST_DIR}/${MASTER_NAME}"
TRACK_BACKUP="${BACKUP_DIR}/${TRACK_NAME}"
MASTER_BACKUP="${BACKUP_DIR}/${MASTER_NAME}"
TRACK_MANIFEST="${BACKUP_DIR}/MIXING_DOCTOR_TRACK.manifest.sha256"
MASTER_MANIFEST="${BACKUP_DIR}/MIXING_DOCTOR_MASTER.manifest.sha256"

STAGING_DIR=""
TRANSACTION_ACTIVE=0
INSTALL_COMMITTED=0
HAD_PREV_TRACK=0
HAD_PREV_MASTER=0
BACKUPS_CREATED=0
CLEANUP_IN_PROGRESS=0

MD_SHA256_MODE=""
select_sha256_tool() {
  if [[ -n "${MD_SHA256_MODE}" ]]; then
    return 0
  fi
  if command -v shasum >/dev/null 2>&1 && shasum -a 256 </dev/null >/dev/null 2>&1; then
    MD_SHA256_MODE="shasum"
  elif command -v sha256sum >/dev/null 2>&1 && sha256sum </dev/null >/dev/null 2>&1; then
    MD_SHA256_MODE="sha256sum"
  elif command -v openssl >/dev/null 2>&1 && openssl dgst -sha256 </dev/null >/dev/null 2>&1; then
    MD_SHA256_MODE="openssl"
  else
    echo "[MixingDoctor] ERROR: No working SHA-256 tool found (tried shasum, sha256sum, openssl)." >&2
    return 1
  fi
}

compute_file_sha256() {
  local target_file="$1"
  select_sha256_tool
  case "${MD_SHA256_MODE}" in
    shasum)
      shasum -a 256 "${target_file}" | awk '{print $1}'
      ;;
    sha256sum)
      sha256sum "${target_file}" | awk '{print $1}'
      ;;
    openssl)
      openssl dgst -sha256 "${target_file}" | awk '{print $NF}'
      ;;
    *)
      return 1
      ;;
  esac
}

generate_bundle_manifest() {
  local bundle_path="$1"
  local manifest_out="$2"

  if [[ ! -d "${bundle_path}" ]]; then
    echo "[MixingDoctor] ERROR: Cannot manifest missing bundle: ${bundle_path}" >&2
    return 1
  fi

  : > "${manifest_out}"
  local rel_entries
  rel_entries="$(cd "${bundle_path}" && find . \( -type f -o -type l \) | LC_ALL=C sort)"

  local rel=""
  while IFS= read -r rel; do
    [[ -z "${rel}" ]] && continue
    local full="${bundle_path}/${rel#./}"
    if [[ -L "${full}" ]]; then
      local link_target=""
      link_target="$(readlink "${full}")"
      printf 'L\t%s\t%s\n' "${link_target}" "${rel}" >> "${manifest_out}"
    else
      local digest=""
      local byte_len=""
      digest="$(compute_file_sha256 "${full}")"
      byte_len="$(wc -c < "${full}" | tr -d '[:space:]')"
      printf 'F\t%s\t%s\t%s\n' "${digest}" "${byte_len}" "${rel}" >> "${manifest_out}"
    fi
  done << EOF
${rel_entries}
EOF
}

verify_bundle_against_manifest() {
  local bundle_path="$1"
  local expected_manifest="$2"
  local label="$3"

  if [[ ! -f "${expected_manifest}" ]]; then
    echo "[MixingDoctor] ERROR: Missing backup manifest for ${label}: ${expected_manifest}" >&2
    return 1
  fi

  local actual_manifest=""
  actual_manifest="$(mktemp "${TMPDIR:-/tmp}/md_manifest_check.XXXXXX")"
  if ! generate_bundle_manifest "${bundle_path}" "${actual_manifest}"; then
    rm -f "${actual_manifest}"
    return 1
  fi

  if ! cmp -s "${expected_manifest}" "${actual_manifest}"; then
    echo "[MixingDoctor] ERROR: Recursive SHA-256 manifest mismatch for ${label} at ${bundle_path}" >&2
    diff -u "${expected_manifest}" "${actual_manifest}" >&2 || true
    rm -f "${actual_manifest}"
    return 1
  fi

  rm -f "${actual_manifest}"
  return 0
}

verify_bundle_structure() {
  local bundle_path="$1"
  local exec_rel="$2"
  local check_no_resource_usage="$3"
  local exec_path="${bundle_path}/${exec_rel}"
  local plist_path="${bundle_path}/Contents/Info.plist"

  if [[ ! -d "${bundle_path}" ]]; then
    echo "[MixingDoctor] ERROR: Bundle directory missing: ${bundle_path}" >&2
    return 1
  fi

  if [[ ! -f "${exec_path}" || ! -s "${exec_path}" ]]; then
    echo "[MixingDoctor] ERROR: Missing or empty executable binary: ${exec_path}" >&2
    return 1
  fi

  if command -v file >/dev/null 2>&1; then
    if ! file -b "${exec_path}" | grep -q "Mach-O"; then
      echo "[MixingDoctor] ERROR: Executable is not a valid Mach-O binary: ${exec_path}" >&2
      return 1
    fi
  fi

  if [[ ! -f "${plist_path}" ]]; then
    echo "[MixingDoctor] ERROR: Missing Info.plist: ${plist_path}" >&2
    return 1
  fi

  if command -v plutil >/dev/null 2>&1; then
    plutil -lint "${plist_path}" >/dev/null
    if [[ "${check_no_resource_usage}" == "1" ]]; then
      if plutil -convert xml1 -o - "${plist_path}" | grep -q "<key>resourceUsage</key>"; then
        echo "[MixingDoctor] ERROR: Unexpected resourceUsage dictionary found in ${plist_path}" >&2
        return 1
      fi
    fi
  fi

  return 0
}

cleanup_and_rollback() {
  local exit_code=$?

  # Prevent recursive trap execution during cleanup/rollback
  trap - EXIT INT TERM
  if [[ "${CLEANUP_IN_PROGRESS}" -eq 1 ]]; then
    exit "${exit_code}"
  fi
  CLEANUP_IN_PROGRESS=1

  if [[ "${exit_code}" -ne 0 && "${TRANSACTION_ACTIVE}" -eq 1 && "${INSTALL_COMMITTED}" -eq 0 ]]; then
    set +e
    local rollback_failed=0

    echo "" >&2
    echo "[MixingDoctor] ERROR: Installation failed (exit ${exit_code}). Rolling back..." >&2

    # Roll back TRACK
    rm -rf "${TRACK_DEST}"
    if [[ "${HAD_PREV_TRACK}" -eq 1 ]]; then
      if [[ -d "${TRACK_BACKUP}" ]] && \
         verify_bundle_against_manifest "${TRACK_BACKUP}" "${TRACK_MANIFEST}" "TRACK backup" && \
         ditto "${TRACK_BACKUP}" "${TRACK_DEST}" && \
         verify_bundle_structure "${TRACK_DEST}" "${TRACK_EXEC}" "0" && \
         verify_bundle_against_manifest "${TRACK_DEST}" "${TRACK_MANIFEST}" "TRACK restored"; then
        echo "[MixingDoctor] Restored and verified ${TRACK_NAME} from backup (SHA-256 manifest matched)." >&2
      else
        echo "[MixingDoctor] ERROR: Failed to restore or verify ${TRACK_NAME} from ${TRACK_BACKUP}." >&2
        rollback_failed=1
      fi
    else
      if [[ -e "${TRACK_DEST}" ]]; then
        echo "[MixingDoctor] ERROR: Failed to remove partially installed ${TRACK_NAME}." >&2
        rollback_failed=1
      else
        echo "[MixingDoctor] Verified removal of newly installed ${TRACK_NAME} (no prior version existed)." >&2
      fi
    fi

    # Roll back MASTER
    rm -rf "${MASTER_DEST}"
    if [[ "${HAD_PREV_MASTER}" -eq 1 ]]; then
      if [[ -d "${MASTER_BACKUP}" ]] && \
         verify_bundle_against_manifest "${MASTER_BACKUP}" "${MASTER_MANIFEST}" "MASTER backup" && \
         ditto "${MASTER_BACKUP}" "${MASTER_DEST}" && \
         verify_bundle_structure "${MASTER_DEST}" "${MASTER_EXEC}" "0" && \
         verify_bundle_against_manifest "${MASTER_DEST}" "${MASTER_MANIFEST}" "MASTER restored"; then
        echo "[MixingDoctor] Restored and verified ${MASTER_NAME} from backup (SHA-256 manifest matched)." >&2
      else
        echo "[MixingDoctor] ERROR: Failed to restore or verify ${MASTER_NAME} from ${MASTER_BACKUP}." >&2
        rollback_failed=1
      fi
    else
      if [[ -e "${MASTER_DEST}" ]]; then
        echo "[MixingDoctor] ERROR: Failed to remove partially installed ${MASTER_NAME}." >&2
        rollback_failed=1
      else
        echo "[MixingDoctor] Verified removal of newly installed ${MASTER_NAME} (no prior version existed)." >&2
      fi
    fi

    killall -9 AudioComponentRegistrar 2>/dev/null || true

    if [[ "${rollback_failed}" -eq 0 ]]; then
      echo "[MixingDoctor] Rollback succeeded: all restorations/removals verified." >&2
    else
      echo "" >&2
      echo "============================================================================" >&2
      echo "[MixingDoctor] CRITICAL ERROR: Rollback failed or could not be verified!" >&2
      if [[ "${BACKUPS_CREATED}" -eq 1 ]]; then
        echo "[MixingDoctor] Backup preserved for manual recovery at:" >&2
        echo "  ${BACKUP_DIR}" >&2
      fi
      echo "============================================================================" >&2
    fi
  fi

  if [[ -n "${STAGING_DIR}" && -d "${STAGING_DIR}" ]]; then
    rm -rf "${STAGING_DIR}" || true
  fi

  exit "${exit_code}"
}

trap cleanup_and_rollback EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

# 1. Locate built .component bundles
TRACK_SRC="$(find "${BUILD_DIR}" -path "*/AU/${TRACK_NAME}" -type d | head -n 1 || true)"
MASTER_SRC="$(find "${BUILD_DIR}" -path "*/AU/${MASTER_NAME}" -type d | head -n 1 || true)"

if [[ -z "${TRACK_SRC}" || -z "${MASTER_SRC}" ]]; then
  echo "[MixingDoctor] ERROR: Built .component bundles not found under ${BUILD_DIR}." >&2
  echo "Run ./scripts/build_step0_3.sh first." >&2
  exit 1
fi

# 2. Pre-validate built bundles before staging
verify_bundle_structure "${TRACK_SRC}" "${TRACK_EXEC}" "1"
verify_bundle_structure "${MASTER_SRC}" "${MASTER_EXEC}" "1"

# 3. Stage, verify, sign, and strictly verify both bundles BEFORE touching Components/
STAGING_DIR="$(mktemp -d "${TMPDIR:-/tmp}/md_install_stage.XXXXXX")"
TRACK_STAGE="${STAGING_DIR}/${TRACK_NAME}"
MASTER_STAGE="${STAGING_DIR}/${MASTER_NAME}"

echo "[MixingDoctor] Staging bundles in ${STAGING_DIR}..."
ditto "${TRACK_SRC}" "${TRACK_STAGE}"
ditto "${MASTER_SRC}" "${MASTER_STAGE}"

verify_bundle_structure "${TRACK_STAGE}" "${TRACK_EXEC}" "1"
verify_bundle_structure "${MASTER_STAGE}" "${MASTER_EXEC}" "1"

echo "[MixingDoctor] Applying ad-hoc local code signatures to staged bundles..."
codesign --force --deep --sign - "${TRACK_STAGE}"
codesign --force --deep --sign - "${MASTER_STAGE}"

echo "[MixingDoctor] Verifying staged bundle signatures..."
codesign --verify --deep --strict --verbose=2 "${TRACK_STAGE}"
codesign --verify --deep --strict --verbose=2 "${MASTER_STAGE}"

# 4. Back up existing installed bundles and verify SHA-256 manifests BEFORE mutating Components/
mkdir -p "${DEST_DIR}"

if [[ -d "${TRACK_DEST}" ]]; then
  HAD_PREV_TRACK=1
fi
if [[ -d "${MASTER_DEST}" ]]; then
  HAD_PREV_MASTER=1
fi

if [[ "${HAD_PREV_TRACK}" -eq 1 || "${HAD_PREV_MASTER}" -eq 1 ]]; then
  mkdir -p "${BACKUP_DIR}"
  BACKUPS_CREATED=1
  if [[ "${HAD_PREV_TRACK}" -eq 1 ]]; then
    echo "[MixingDoctor] Backing up existing ${TRACK_NAME} -> ${BACKUP_DIR}/"
    generate_bundle_manifest "${TRACK_DEST}" "${TRACK_MANIFEST}"
    ditto "${TRACK_DEST}" "${TRACK_BACKUP}"
    verify_bundle_structure "${TRACK_BACKUP}" "${TRACK_EXEC}" "0"
    verify_bundle_against_manifest "${TRACK_BACKUP}" "${TRACK_MANIFEST}" "TRACK backup"
    echo "[MixingDoctor] Verified SHA-256 backup manifest: ${TRACK_BACKUP}"
  fi
  if [[ "${HAD_PREV_MASTER}" -eq 1 ]]; then
    echo "[MixingDoctor] Backing up existing ${MASTER_NAME} -> ${BACKUP_DIR}/"
    generate_bundle_manifest "${MASTER_DEST}" "${MASTER_MANIFEST}"
    ditto "${MASTER_DEST}" "${MASTER_BACKUP}"
    verify_bundle_structure "${MASTER_BACKUP}" "${MASTER_EXEC}" "0"
    verify_bundle_against_manifest "${MASTER_BACKUP}" "${MASTER_MANIFEST}" "MASTER backup"
    echo "[MixingDoctor] Verified SHA-256 backup manifest: ${MASTER_BACKUP}"
  fi
fi

# 5. Transactional installation (rollback automatically restores/cleans up on any failure)
TRANSACTION_ACTIVE=1

echo "[MixingDoctor] Installing ${TRACK_NAME} -> ${DEST_DIR}/"
rm -rf "${TRACK_DEST}"
ditto "${TRACK_STAGE}" "${TRACK_DEST}"

echo "[MixingDoctor] Installing ${MASTER_NAME} -> ${DEST_DIR}/"
rm -rf "${MASTER_DEST}"
ditto "${MASTER_STAGE}" "${MASTER_DEST}"

echo "[MixingDoctor] Verifying installed bundle signatures..."
codesign --verify --deep --strict --verbose=2 "${TRACK_DEST}"
codesign --verify --deep --strict --verbose=2 "${MASTER_DEST}"

echo "[MixingDoctor] Refreshing AudioComponentRegistrar..."
killall -9 AudioComponentRegistrar 2>/dev/null || true
sleep 1

if command -v auval >/dev/null 2>&1; then
  echo "[MixingDoctor] Validating MIXING DOCTOR TRACK (aufx Mdtr MxDr)..."
  auval -v aufx Mdtr MxDr

  echo "[MixingDoctor] Validating MIXING DOCTOR MASTER (aufx Mdms MxDr)..."
  auval -v aufx Mdms MxDr

  INSTALL_COMMITTED=1
  echo "[MixingDoctor] Installation and AU validation complete."
  if [[ "${BACKUPS_CREATED}" -eq 1 ]]; then
    echo "[MixingDoctor] Previous bundle backups preserved at: ${BACKUP_DIR}"
  fi
  exit 0
else
  # Policy B: Keep signed installed bundles + backups, but explicitly report
  # incomplete validation and return non-zero exit status 2.
  INSTALL_COMMITTED=1
  echo "[MixingDoctor] STATUS: INSTALLED — AU VALIDATION NOT PERFORMED (auval command not found)." >&2
  if [[ "${BACKUPS_CREATED}" -eq 1 ]]; then
    echo "[MixingDoctor] Previous bundle backups preserved at: ${BACKUP_DIR}"
  fi
  exit 2
fi
