# MIXING DOCTOR — PHASE 0.4.1 BUILD & INSTALL WRAPPER SCRIPT AUDIT (REV 3.1)

- **Document ID:** `MD-PHASE-0.4.1-SCRIPT-REV3_1`
- **Baseline Commit:** `c0a9423a8ff6865d288861754572b57a58e9fdea`
- **Authorization Status:** **SPECIFICATION & AUDIT ONLY — NO SCRIPT CREATED OR MODIFIED IN `scripts/`**

---

## 1. Error-Handling Bugs Found Across REV 3 (`PHASE0_4_1_BUILD_SCRIPT_AUDIT_REV3.md`)

### 1.1 Inverted Exit Status Bug (`if ! cmd; then RC=$?`) — `REV3.md` lines 115–120
In REV 3:
```bash
BUILD_RC=0
if ! run_logged_stage "build_step0_3.sh" "${SCRIPT_DIR}/build_step0_3.sh"; then
  BUILD_RC=$?
  echo "[MixingDoctor] ERROR: Build stage failed (exit=${BUILD_RC}). See ${LOG_FILE}" >&2
  exit 1
fi
```
**Why this fails in Bash (POSIX / Apple Bash 3.2.57):**
1. The `!` pipeline negation operator inverts the exit status of `run_logged_stage` *before* assigning `$?`. Whenever `run_logged_stage` fails with any non-zero code (e.g., `1`, `2`, `126`, `127`), `! run_logged_stage ...` evaluates to status `0` (so the `then` branch runs) and `$?` inside the `then` block is **always `0`**. Consequently, `exit=${BUILD_RC}` prints `exit=0` on a failed build!
2. Even after removing `!`, the original REV 3 script hardcodes `exit 1` instead of `exit "${BUILD_RC}"`, destroying non-`1` upstream failure codes (such as `126`, `127`, `130`, `143`, or `2`).

### 1.2 Second Review of All Other REV 3 Error-Handling Sites
Inspecting every remaining branch in `PHASE0_4_1_BUILD_SCRIPT_AUDIT_REV3.md`:
- **Line 82 (`if ! mkdir -p ... || ! : > "${LOG_FILE}"`):** Safe because it does NOT read `$?` and immediately exits `1`, though isolating `mkdir -p` vs `: > "${LOG_FILE}"` under `set +e` provides clearer diagnostics and exact `RC` reporting.
- **Line 88 (`log_msg` using `| tee -a`):** Under `set -euo pipefail`, if disk becomes full *after* `install_step0_3.sh` already returned `2` (`auval` absent) or `0`, calling `log_msg` at lines 174/177 (`PARTIAL (exit 2)`) would fail inside `tee` and cause `set -e` to abort with `1`, overwriting `INSTALL_RC=2`! **Fix:** final status logging after `install_step0_3.sh` finishes must be `log_msg ... || true` (and echo fallback to `stderr`) so post-install exit codes `0` and `2` are never overwritten by a late `tee` I/O failure.
- **Lines 107–112 (`run_logged_stage`):** Atomic capture `pipe_results=( "${PIPESTATUS[@]}" )` is retained (fixing Rev 2's dual-access `PIPESTATUS` bug). Notice: if `tee_rc != 0` AND `cmd_rc != 0`, we report **both** (`cmd_rc=${cmd_rc}, tee_rc=${tee_rc}`) and return non-zero (`cmd_rc` if `cmd_rc != 0`, else `tee_rc`), never silently masking either failure.
- **Line 181 (`else ... exit 1`):** Replaced with `exit "${INSTALL_RC}"` so `install_step0_3.sh` exit status (`1`, `130`, etc.) is preserved verbatim without being overwritten by `echo` or hardcoded `1`.

---

## 2. Corrected Bash 3.2.57 Reference Pattern (`set -euo pipefail` Safe)

```bash
#!/usr/bin/env bash
# REV 3.1 Verified Bash 3.2.57+ specification for build_and_install.sh (macOS).
# Specification-only reference: NOT written to scripts/build_and_install.sh.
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

set +e
mkdir -p "${LOG_DIR}" 2>/dev/null
MKDIR_RC=$?
if [[ "${MKDIR_RC}" -eq 0 ]]; then
  : > "${LOG_FILE}" 2>/dev/null
  LOG_INIT_RC=$?
else
  LOG_INIT_RC="${MKDIR_RC}"
fi
set -e

if [[ "${LOG_INIT_RC}" -ne 0 ]]; then
  echo "[MixingDoctor] ERROR: Cannot create or write log file '${LOG_FILE}' (exit=${LOG_INIT_RC})." >&2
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
    echo "[MixingDoctor] ERROR: Logging failure during ${stage_label} (tee_rc=${tee_rc}, cmd_rc=${cmd_rc})." >&2
    if [[ "${cmd_rc}" -ne 0 ]]; then
      return "${cmd_rc}"
    fi
    return "${tee_rc}"
  fi
  return "${cmd_rc}"
}

# 1. Build + CTest (NO '!' negation; exact BUILD_RC preserved)
set +e
run_logged_stage "build_step0_3.sh" "${SCRIPT_DIR}/build_step0_3.sh"
BUILD_RC=$?
set -e

if [[ "${BUILD_RC}" -ne 0 ]]; then
  echo "[MixingDoctor] ERROR: Build stage failed (exit=${BUILD_RC}). See ${LOG_FILE}" >&2
  exit "${BUILD_RC}"
fi

# 2. Verify built .component bundles and requested architectures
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

# 3. Transactional Install + AU Validation (preserves 0, 2, or exact INSTALL_RC)
set +e
run_logged_stage "install_step0_3.sh" "${SCRIPT_DIR}/install_step0_3.sh"
INSTALL_RC=$?
set -e

if [[ "${INSTALL_RC}" -eq 0 ]]; then
  log_msg "[MixingDoctor] SUCCESS: Build, arch check, install, and auval passed. Log: ${LOG_FILE}" || true
  exit 0
elif [[ "${INSTALL_RC}" -eq 2 ]]; then
  log_msg "[MixingDoctor] PARTIAL (exit 2): Installed & signed, auval not found. Log: ${LOG_FILE}" || true
  exit 2
else
  echo "[MixingDoctor] ERROR: Install stage failed (exit=${INSTALL_RC}; rollback handled by install_step0_3.sh). Log: ${LOG_FILE}" >&2
  exit "${INSTALL_RC}"
fi
```

---

## 3. Edge-Case Verification Matrix & Future Test Protocol *(NOT EXECUTED)*

| Edge Case | Expected Behavior in REV 3.1 Pattern | Required Future Test (`NOT EXECUTED`) |
|---|---|---|
| **Build failure (`exit 2`, `13`, `127`)** | `set +e ... BUILD_RC=$?` preserves exact non-zero `BUILD_RC` (never `0` via `!`); aborts before install; `exit "${BUILD_RC}"`. | Mock `build_step0_3.sh` exiting `13` $\to$ assert wrapper exits `13` and logs `exit=13`. |
| **`tee` failure (`ENOSPC` / `EIO`)** | Atomic `pipe_results=( "${PIPESTATUS[@]}" )` catches `tee_rc != 0`; preserves `cmd_rc` if non-zero, else returns `tee_rc`; post-install banner uses `|| true` so `exit 2` is not clobbered. | Mock `tee` failing (`exit 4`) while build exits `0` $\to$ assert wrapper exits `4`. |
| **Log creation failure** | Pre-flight `mkdir -p` + `: > "${LOG_FILE}"` fails cleanly (`exit 1`) before starting build/install. | Run with `MD_LOG_DIR=/dev/null/invalid` $\to$ assert `exit 1` and `build_step0_3.sh` not called. |
| **Rollback (`install_step0_3.sh` fail)** | `install_step0_3.sh` performs SHA-256 verified rollback and returns `1` (or signal code); wrapper preserves `INSTALL_RC` verbatim via `exit "${INSTALL_RC}"`. | Mock `install_step0_3.sh` returning `1` (or `42`) $\to$ assert wrapper exits `1` (or `42`). |
| **`auval` absent (`exit 2`)** | Wrapper propagates `INSTALL_RC=2` without clobbering even if final `log_msg` hits disk-full. | Mock `install_step0_3.sh` returning `2` $\to$ assert wrapper exits `2`. |
