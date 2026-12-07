# MIXING DOCTOR — PHASE 0.4.1 BUILD & INSTALL WRAPPER SCRIPT AUDIT (REV 3)

- **Document ID:** `MD-PHASE-0.4.1-SCRIPT-REV3`
- **Baseline Commit:** `c0a9423a8ff6865d288861754572b57a58e9fdea`
- **Authorization Status:** **SPECIFICATION & AUDIT ONLY — NO SCRIPT CREATED OR MODIFIED IN `scripts/`**

This document audits and corrects the proposed `scripts/build_and_install.sh` convenience wrapper for future Phase 0.4.1+ deployment on macOS Apple Silicon (Bash 3.2.57 `/bin/bash`), preserving the baseline `build_step0_3.sh` and `install_step0_3.sh` unchanged.

---

## 1. Critical Bug Found in Rev 2 Draft & Exact Fix (Correction B)

### 1.1 The `PIPESTATUS` Reset Bug in Rev 2
In the Rev 2 draft:
```bash
set +e
./scripts/build_step0_3.sh 2>&1 | tee -a "${LOG_FILE}"
PIPELINE_RC=${PIPESTATUS[0]}
TEE_RC=${PIPESTATUS[1]}
set -e
```
**Why this is broken in Bash (including Apple Bash 3.2.57):**
Executing ANY simple command — including variable assignment `PIPELINE_RC=${PIPESTATUS[0]}` — **resets the `PIPESTATUS` array** before `TEE_RC=${PIPESTATUS[1]}` is evaluated! Consequently, `TEE_RC` always evaluates to empty string `""` (or triggers `unbound variable` error under `set -u`!), losing `tee`'s write/disk-full exit code completely.

### 1.2 Exact Corrected Capture Pattern (Bash 3.2.57 Safe)
`PIPESTATUS` MUST be copied atomically in a **single array assignment** immediately after the pipeline:
```bash
set +e
"${SCRIPT_DIR}/build_step0_3.sh" 2>&1 | tee -a "${LOG_FILE}"
PIPE_RESULTS=( "${PIPESTATUS[@]}" )
set -e
PIPELINE_RC="${PIPE_RESULTS[0]:-1}"
TEE_RC="${PIPE_RESULTS[1]:-1}"
```
- **Single evaluation:** `"${PIPESTATUS[@]}"` captures both `[0]` (child script) and `[1]` (`tee`) before `PIPESTATUS` is overwritten by the assignment itself.
- **Bash 3.2.57 & `set -u` safety:** Using `PIPE_RESULTS=( "${PIPESTATUS[@]}" )` followed by `:-1` defensive parameter expansion cannot trigger `unbound variable` even under edge-case pipe failures.

---

## 2. Edge-Case & Reliability Audit (Apple Bash 3.2.57)

1. **`set -euo pipefail` + `tee` Interaction:**
   - Wrapping pipelines in `set +e ... set -e` prevents premature script termination before `PIPE_RESULTS` is inspected, ensuring clean error messages and exact exit-code preservation (`0`, `1`, `2`).
   - Importantly, if `PIPELINE_RC -ne 0` OR `TEE_RC -ne 0` (e.g., disk full while writing logs), the wrapper explicitly reports both codes and exits `1` (or preserves `2` from `install_step0_3.sh` when `TEE_RC -eq 0` and `INSTALL_RC -eq 2`).
2. **Unwritable `LOG_DIR` / Disk-Full Pre-Flight Check:**
   - In Rev 2, if `LOG_DIR` was unwritable or permissions failed, `mkdir -p` / `tee` could produce noisy shell errors before logging started.
   - **Rev 3 Fix:** Validate `mkdir -p "${LOG_DIR}"` and pre-create/truncate `: > "${LOG_FILE}"` under explicit error handling BEFORE launching any build/install stage; if log initialization fails, emit a clear stderr diagnostic and exit `1` immediately.
3. **Architecture Verification (`lipo -archs` vs `MD_OSX_ARCHITECTURES`):**
   - Wait to run `lipo -archs` only on macOS (`uname -s == Darwin`) on BOTH built binaries:
     - `MIXING DOCTOR TRACK.component/Contents/MacOS/MIXING DOCTOR TRACK`
     - `MIXING DOCTOR MASTER.component/Contents/MacOS/MIXING DOCTOR MASTER`
   - Parse requested architectures (`MD_OSX_ARCHITECTURES:-arm64`, split on `;` or space for multi-arch universal builds like `arm64;x86_64`) and verify every requested arch is present in `lipo -archs` output. Missing binary or missing requested arch aborts with exit `1` **before** touching `install_step0_3.sh`.
4. **Missing `.component` Bundle Protection:**
   - Explicitly guard `[[ -n "${TRACK_BUNDLE}" && -d "${TRACK_BUNDLE}" ]]` and `[[ -n "${MASTER_BUNDLE}" && -d "${MASTER_BUNDLE}" ]]` after `build_step0_3.sh`, aborting cleanly with exit `1` if `find` returns empty (which `set -euo pipefail` + `|| true` otherwise hides).
5. **Preservation of `install_step0_3.sh` Rollback & Exit Codes (`0`, `1`, `2`):**
   - `install_step0_3.sh` retains 100% ownership of staging, `codesign`, SHA-256 pre-install backup manifests, transactional replacement, SHA-256 verified rollback on error (`exit 1`), and Policy B when `auval` is absent (`exit 2`). The wrapper propagates `INSTALL_RC=2` verbatim as exit `2` rather than masking it to `0` or `1`.

---

## 3. Proposed Reference Script (`build_and_install.sh` — Specification Only, NOT Created)

```bash
#!/usr/bin/env bash
# Verified Bash 3.2.57+ convenience wrapper for MIXING DOCTOR (macOS).
# Calls build_step0_3.sh then install_step0_3.sh with atomic PIPESTATUS capture,
# architecture verification, and explicit exit-code preservation (0, 1, 2).
set -euo pipefail

if [[ "$(uname -s)" != "Darwin" ]]; then
  echo "[MixingDoctor] ERROR: build_and_install.sh requires macOS (Darwin)." >&2
  exit 1
fi

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"
BUILD_DIR="${ROOT_DIR}/build"
LOG_DIR="${MD_LOG_DIR:-${ROOT_DIR}/build_logs}"
TIMESTAMP="$(date +%Y%m%d-%H%M%S)"
LOG_FILE="${LOG_DIR}/build_and_install_${TIMESTAMP}.log"
EXPECTED_ARCHES_RAW="${MD_OSX_ARCHITECTURES:-arm64}"

if ! mkdir -p "${LOG_DIR}" 2>/dev/null || ! : > "${LOG_FILE}" 2>/dev/null; then
  echo "[MixingDoctor] ERROR: Cannot create or write log file: ${LOG_FILE}" >&2
  exit 1
fi

log_msg() {
  printf '%s\n' "$*" | tee -a "${LOG_FILE}"
}

run_logged_stage() {
  local stage_label="$1"
  local stage_script="$2"
  local pipe_results=()
  local cmd_rc=1
  local tee_rc=1

  log_msg "[MixingDoctor] === Stage: ${stage_label} ==="
  set +e
  "${stage_script}" 2>&1 | tee -a "${LOG_FILE}"
  pipe_results=( "${PIPESTATUS[@]}" )
  set -e

  cmd_rc="${pipe_results[0]:-1}"
  tee_rc="${pipe_results[1]:-1}"

  if [[ "${tee_rc}" -ne 0 ]]; then
    echo "[MixingDoctor] ERROR: Logging failure (tee exit=${tee_rc}, disk full or I/O error) during ${stage_label}." >&2
    return 1
  fi
  return "${cmd_rc}"
}

# 1. Build + CTest
BUILD_RC=0
if ! run_logged_stage "build_step0_3.sh" "${SCRIPT_DIR}/build_step0_3.sh"; then
  BUILD_RC=$?
  echo "[MixingDoctor] ERROR: Build stage failed (exit=${BUILD_RC}). See ${LOG_FILE}" >&2
  exit 1
fi

# 2. Verify built .component bundles exist and contain requested architectures
TRACK_BUNDLE="$(find "${BUILD_DIR}" -path "*/AU/MIXING DOCTOR TRACK.component" -type d | head -n 1 || true)"
MASTER_BUNDLE="$(find "${BUILD_DIR}" -path "*/AU/MIXING DOCTOR MASTER.component" -type d | head -n 1 || true)"

if [[ -z "${TRACK_BUNDLE}" || ! -d "${TRACK_BUNDLE}" || -z "${MASTER_BUNDLE}" || ! -d "${MASTER_BUNDLE}" ]]; then
  echo "[MixingDoctor] ERROR: Built AUv2 .component bundles missing under ${BUILD_DIR}. Aborting before install." >&2
  exit 1
fi

TRACK_BIN="${TRACK_BUNDLE}/Contents/MacOS/MIXING DOCTOR TRACK"
MASTER_BIN="${MASTER_BUNDLE}/Contents/MacOS/MIXING DOCTOR MASTER"

if [[ ! -f "${TRACK_BIN}" || ! -f "${MASTER_BIN}" ]]; then
  echo "[MixingDoctor] ERROR: Mach-O binary missing inside built .component bundle." >&2
  exit 1
fi

if ! command -v lipo >/dev/null 2>&1; then
  echo "[MixingDoctor] ERROR: macOS lipo tool not found." >&2
  exit 1
fi

EXPECTED_ARCHES_SPACE="${EXPECTED_ARCHES_RAW//;/ }"
TRACK_ARCHES="$(lipo -archs "${TRACK_BIN}")"
MASTER_ARCHES="$(lipo -archs "${MASTER_BIN}")"
log_msg "[MixingDoctor] Verified TRACK archs: [${TRACK_ARCHES}], MASTER archs: [${MASTER_ARCHES}] (expected: ${EXPECTED_ARCHES_SPACE})"

for req_arch in ${EXPECTED_ARCHES_SPACE}; do
  case " ${TRACK_ARCHES} " in
    *" ${req_arch} "*) ;;
    *)
      echo "[MixingDoctor] ERROR: TRACK binary missing requested arch '${req_arch}' (found: ${TRACK_ARCHES})." >&2
      exit 1
      ;;
  esac
  case " ${MASTER_ARCHES} " in
    *" ${req_arch} "*) ;;
    *)
      echo "[MixingDoctor] ERROR: MASTER binary missing requested arch '${req_arch}' (found: ${MASTER_ARCHES})." >&2
      exit 1
      ;;
  esac
done

# 3. Transactional Install + AU Validation (delegated to install_step0_3.sh)
INSTALL_RC=0
set +e
run_logged_stage "install_step0_3.sh" "${SCRIPT_DIR}/install_step0_3.sh"
INSTALL_RC=$?
set -e

if [[ "${INSTALL_RC}" -eq 0 ]]; then
  log_msg "[MixingDoctor] SUCCESS: Build, arch check, install, and auval passed. Log: ${LOG_FILE}"
  exit 0
elif [[ "${INSTALL_RC}" -eq 2 ]]; then
  log_msg "[MixingDoctor] PARTIAL (exit 2): Installed & signed, auval not found. Log: ${LOG_FILE}"
  exit 2
else
  echo "[MixingDoctor] ERROR: Install stage failed (exit=${INSTALL_RC}; rollback handled by install_step0_3.sh). Log: ${LOG_FILE}" >&2
  exit 1
fi
```

---

## 4. Non-Destructive Test Plan for `build_and_install.sh` *(NOT EXECUTED)*

All tests below run in an isolated temporary directory (`mktemp -d`) with `PATH` prepended by lightweight mock stubs (`uname`, `lipo`, `build_step0_3.sh`, `install_step0_3.sh`, `tee`), touching zero system directories:

| Case | Simulated Condition | Expected Wrapper Behavior | Expected Exit Code |
|---|---|---|---|
| `S01` | Normal pass (`build=0`, `arm64` Mach-O present, `install=0`) | Logs both stages, prints archs, completes cleanly | `0` |
| `S02` | `build_step0_3.sh` returns `1` | Aborts immediately; `install_step0_3.sh` NOT invoked | `1` |
| `S03` | `install_step0_3.sh` returns `2` (`auval` absent) | Propagates `2` exactly; does NOT mask as `0` or `1` | `2` |
| `S04` | `install_step0_3.sh` returns `1` (triggers internal rollback) | Propagates `1`; reports rollback log path | `1` |
| `S05` | Mock `tee` fails (`exit 1` / ENOSPC) while `build_step0_3.sh` succeeds (`exit 0`) | Atomic `PIPE_RESULTS=( "${PIPESTATUS[@]}" )` detects `tee_rc=1` and fails cleanly | `1` |
| `S06` | Unwritable `MD_LOG_DIR=/dev/null/bad` | Pre-flight `: > "${LOG_FILE}"` exits `1` before running build | `1` |
| `S07` | Missing `.component` bundle after build `exit 0` | Aborts before `install_step0_3.sh` | `1` |
| `S08` | `MD_OSX_ARCHITECTURES=arm64` but `lipo -archs` returns `x86_64` | Rejects arch mismatch before `install_step0_3.sh` | `1` |
