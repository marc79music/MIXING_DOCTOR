# MIXING DOCTOR — PHASE 0.4.1 BUILD & INSTALL SCRIPT AUDIT (REV 3.6)

- **Document ID:** `MD-PHASE-0.4.1-SCRIPT-REV3_6`
- **Repository:** `https://github.com/marc79music/MIXING_DOCTOR` (`branch: main`)
- **Baseline Commit:** `c0a9423a8ff6865d288861754572b57a58e9fdea` (`Phase 0 Step 0.3.3 FINAL`)
- **Authorization Status:** **SPECIFICATION & AUDIT ONLY — ZERO SCRIPT FILES CREATED OR MODIFIED IN `scripts/`**

---

## 0. Epistemic Classification Ledger

- **[Verified by Source Inspection]** — Inspected directly in the actual repository source code at baseline commit `c0a9423a8ff6865d288861754572b57a58e9fdea`.
- **[Verified by Mathematical / Shell Semantic Analysis]** — Evaluated against POSIX.1-2017 shell standard and Apple Bash 3.2.57 execution semantics.
- **[Proposed Specification]** — Proposed reference pattern for Phase 0.4.1 (NOT yet implemented in `scripts/`).
- **[Not Yet Validated on Apple Silicon]** — Requires running on physical macOS terminal.

---

## 1. Analysis of Bash `set -e` Global Scope & Helper Function Contract

### 1.1 Root Cause of the Global Scope Defect in Previous Revisions **[Verified by Shell Semantic Analysis]**
In Bash 3.2.57 through Bash 5.2:
- Shell options configured via `set -e` / `set +e` (`errexit`) are **shell-global**, not function-scoped.
- If a helper function executes `set -e` internally before returning, `errexit` becomes active in the caller's context immediately before the `return` statement is executed.
- When the helper returns any non-zero exit status ($1, 2, 13, 127$), the caller's simple command triggers `errexit` instantly, **aborting the script before the caller can execute `RC=$?`**.
- This breaks:
  1. Detailed error diagnostic logging in caller blocks,
  2. Status handling for non-fatal non-zero codes such as `install_step0_3.sh` exit status `2` (`auval` absent, but bundles successfully staged and signed).

### 1.2 Mandatory `set -e` Ownership Architecture in REV 3.6 **[Proposed Specification]**
1. **Exclusive Top-Level Ownership:**
   Only top-level script statements are permitted to modify shell options `set -e` and `set +e`.
2. **Helper Function Invariant:**
   `run_logged_stage()` and `log_msg()` **MUST NEVER** invoke `set -e` or `set +e`.
   `run_logged_stage()` includes a defensive guard:
   ```bash
   if [[ "$-" == *e* ]]; then
     echo "[MixingDoctor] INTERNAL ERROR: run_logged_stage called with set -e active." >&2
     return 99
   fi
   ```
3. **Atomic Pipeline Capture:**
   The stage command is executed in a pipeline:
   ```bash
   "${stage_script}" 2>&1 | tee -a "${LOG_FILE}"
   pipe_results=( "${PIPESTATUS[@]}" )
   ```
   `pipe_results` is captured **immediately with zero intervening commands**. Both `cmd_rc = pipe_results[0]` and `tee_rc = pipe_results[1]` are evaluated distinctly.

---

## 2. Line-by-Line Audit of Existing Baseline Scripts **[Verified by Source Inspection]**

All scripts in `MixingDoctor/scripts/` remain strictly identical to baseline commit `c0a9423a8ff6865d288861754572b57a58e9fdea`:

### 2.1 `scripts/build_step0_3.sh` (46 lines)
- Line 2: `set -euo pipefail`.
- Line 4: `ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"` — command substitution is sound; propagates error on failure.
- Line 6: `OS_NAME="$(uname -s)"` — sound.
- Line 34: `cmake --build "${BUILD_DIR}" --parallel` — executes under `set -e`; aborts immediately on compiler failure.
- Line 37: `ctest --test-dir "${BUILD_DIR}" --output-on-failure` — aborts immediately on test failure.
- Line 42: `find "${BUILD_DIR}/plugins" -maxdepth 4 -name "*.component" -print || true` — intentional non-fatal informational listing.
- *Audit Result:* **Clean.** Zero `!` pipeline bugs, zero PIPESTATUS anomalies.

### 2.2 `scripts/install_step0_3.sh` (377 lines)
- Line 9: `set -euo pipefail`.
- Lines 182–264: `cleanup_and_rollback()` trap:
  * Clears active trap: `trap - EXIT INT TERM` (line 186).
  * Line 193: sets `set +e` inside the trap body. Safe because it terminates via `exit "${exit_code}"` (line 263).
  * *Observation 1 (Rollback Failure Exit Code):* When rollback fails (`rollback_failed=1`), line 250 logs `CRITICAL ERROR: Rollback failed or could not be verified!`, but line 263 still executes `exit "${exit_code}"` (`1`). The exit code does not distinguish a successful rollback from a failed rollback; caller must inspect stderr/log.
  * *Observation 2 (`pipefail` + `grep -q` SIGPIPE Risk on Line 172):*
    `if plutil -convert xml1 -o - "${plist_path}" | grep -q "<key>resourceUsage</key>"; then`
    Under `set -o pipefail`, if `grep -q` exits upon finding the string while `plutil` is still writing, `plutil` may receive `SIGPIPE` (`141`), causing the pipeline to return `141` (evaluating FALSE in `if`). Masked on small plists where write completes in a single system buffer.
- Lines 124, 129, 158: `!` negations all return 1 immediately without reading `$?`.
- Lines 354–376: Exit code behavior:
  * `0`: Installed, signed, and validated by `auval`.
  * `1`: Staging, signing, or installation failed; rollback completed.
  * `2`: Installed and signed, but `auval` command was not found on the host (`INSTALL_COMMITTED=1`, backups preserved).
- *Audit Result:* **Baseline functioning validated.** Identified edge-case observations documented for future hardening; baseline remains untouched.

### 2.3 `scripts/uninstall_step0_3.sh` (21 lines)
- Line 2: `set -euo pipefail`.
- Lines 8–17: Uninstalls components from `~/Library/Audio/Plug-Ins/Components`, removes stale `/tmp/md_${UID_NUM}` sockets, refreshes `AudioComponentRegistrar`.
- *Audit Result:* **Clean and sound.**

---

## 3. Verified REV 3.6 Reference Specification (`build_and_install.sh`) **[Proposed Specification]**

The reference implementation below enforces strict top-level `set -e` ownership and is syntax-checked against Apple Bash 3.2.57 (`bash -n`):

```bash
#!/usr/bin/env bash
# REV 3.6 Verified Bash 3.2.57+ specification for build_and_install.sh (macOS).
# SPECIFICATION-ONLY REFERENCE: NOT written to scripts/build_and_install.sh.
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

# 1. Safe log initialization with top-level errexit control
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

# Contract: Helper MUST NOT touch set -e / set +e. Caller MUST manage errexit.
run_logged_stage() {
  local stage_label="$1"
  local stage_script="$2"
  local pipe_results=()
  local cmd_rc=1
  local tee_rc=1

  if [[ "$-" == *e* ]]; then
    echo "[MixingDoctor] INTERNAL ERROR: run_logged_stage(${stage_label}) called with set -e active." >&2
    return 99
  fi

  printf '%s\n' "[MixingDoctor] === Stage: ${stage_label} ===" | tee -a "${LOG_FILE}" || true
  "${stage_script}" 2>&1 | tee -a "${LOG_FILE}"
  pipe_results=( "${PIPESTATUS[@]}" )

  cmd_rc="${pipe_results[0]:-1}"
  tee_rc="${pipe_results[1]:-1}"

  if [[ "${tee_rc}" -ne 0 ]]; then
    echo "[MixingDoctor] ERROR: Logging (tee) failure during ${stage_label} (tee_rc=${tee_rc}, cmd_rc=${cmd_rc})." >&2
    if [[ "${cmd_rc}" -ne 0 ]]; then
      return "${cmd_rc}"
    fi
    return "${tee_rc}"
  fi
  return "${cmd_rc}"
}

# 2. Stage 1: Build + CTest
set +e
run_logged_stage "build_step0_3.sh" "${SCRIPT_DIR}/build_step0_3.sh"
BUILD_RC=$?
set -e

if [[ "${BUILD_RC}" -ne 0 ]]; then
  echo "[MixingDoctor] ERROR: Build stage failed (exit=${BUILD_RC}). See ${LOG_FILE}" >&2
  exit "${BUILD_RC}"
fi

# 3. Stage 2: Pre-Install Bundle and Architecture Validation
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

# 4. Stage 3: Transactional Install + AU Validation
set +e
run_logged_stage "install_step0_3.sh" "${SCRIPT_DIR}/install_step0_3.sh"
INSTALL_RC=$?
set -e

if [[ "${INSTALL_RC}" -eq 0 ]]; then
  log_msg "[MixingDoctor] SUCCESS: Build, arch check, install, and auval passed. Log: ${LOG_FILE}" || \
    echo "[MixingDoctor] SUCCESS: Build, arch check, install, and auval passed (final log write failed). Log: ${LOG_FILE}" >&2
  exit 0
elif [[ "${INSTALL_RC}" -eq 2 ]]; then
  log_msg "[MixingDoctor] PARTIAL (exit 2): Installed & signed, auval not found. Log: ${LOG_FILE}" || \
    echo "[MixingDoctor] PARTIAL (exit 2): Installed & signed, auval not found (final log write failed). Log: ${LOG_FILE}" >&2
  exit 2
else
  echo "[MixingDoctor] ERROR: Install stage failed (exit=${INSTALL_RC}; see rollback output in ${LOG_FILE})." >&2
  exit "${INSTALL_RC}"
fi
```

---

## 4. Edge-Case Verification Matrix (`SH-01` .. `SH-08`) *(NOT EXECUTED)*

| ID | Test Scenario | Trigger / Mock | Expected Behavior & Verification Point |
|:---|:---|:---|:---|
| `SH-01` | Build failure with non-zero exit ($13$) | Mock `build_step0_3.sh` returns $13$. | `BUILD_RC=13` captured; logs `ERROR: Build stage failed (exit=13)`; script terminates with **exit status 13**. |
| `SH-02` | `tee` failure on full disk ($ENOSPC$) | Mock `tee` returns $4$; script returns $0$. | `pipe_results[1] == 4`; logs `tee_rc=4, cmd_rc=0`; script terminates with **exit status 4**. |
| `SH-03` | Both stage and `tee` fail concurrently | Mock `build_step0_3.sh` returns $7$; `tee` returns $4$. | Logs both error codes; returns primary stage code; script terminates with **exit status 7**. |
| `SH-04` | Unwritable log directory | Set `MD_LOG_DIR=/proc/invalid_dir`. | Pre-flight test detects `LOG_INIT_RC != 0`; outputs error to stderr; terminates with **exit status 1** before build runs. |
| `SH-05` | Architecture mismatch | Request `x86_64` on an `arm64`-only build. | `lipo -archs` validation catches missing arch; aborts before install with **exit status 1**. |
| `SH-06` | Installation failure with verified rollback | Mock `install_step0_3.sh` failure ($exit = 1$). | Rollback restores previous bundles; `INSTALL_RC=1` captured; script terminates with **exit status 1**. |
| `SH-07` | Installation failure with failed rollback | Corrupt backup directory during install. | `install_step0_3.sh` logs `CRITICAL ERROR`; wrapper captures exit code and terminates with **exit status 1**. |
| `SH-08` | `auval` tool absent on build machine | Mock `install_step0_3.sh` returning $2$. | `INSTALL_RC=2` captured; script logs `PARTIAL (exit 2)` and terminates with **exit status 2**. |

---
**END OF SCRIPT AUDIT REV 3.6**
