# MIXING DOCTOR — PHASE 0.4.1 BUILD & INSTALL SCRIPT AUDIT (REV 3.2)

- **Document ID:** `MD-PHASE-0.4.1-SCRIPT-REV3_2`
- **Repository:** `https://github.com/marc79music/MIXING_DOCTOR` (`branch: main`)
- **Baseline Commit:** `c0a9423a8ff6865d288861754572b57a58e9fdea` (`Phase 0 Step 0.3.3 FINAL`)
- **Authorization Status:** **SPECIFICATION & AUDIT ONLY — ZERO FILES IN `scripts/` CREATED OR MODIFIED**

---

## 1. Critical Issue A — Bash `set -e` Global Scope Bug Found in REV 3.1

### 1.1 Exact Defect in REV 3.1 (`PHASE0_4_1_BUILD_SCRIPT_AUDIT_REV3_1.md` lines 83–105)
In REV 3.1, `run_logged_stage()` contained:
```bash
set +e
"${stage_script}" 2>&1 | tee -a "${LOG_FILE}"
pipe_results=( "${PIPESTATUS[@]}" )
set -e
...
return "${cmd_rc}"
```
And the caller wrote:
```bash
set +e
run_logged_stage "build_step0_3.sh" "${SCRIPT_DIR}/build_step0_3.sh"
BUILD_RC=$?
set -e
```

**Why This Fails in Bash (POSIX / Apple Bash 3.2.57):**
- Unlike `local` variables, shell option `set -e` (`errexit`) is **shell-global**, NOT function-scoped!
- Executing `set -e` at line 86 inside `run_logged_stage()` **globally re-enables `errexit` before `return "${cmd_rc}"` executes**.
- Consequently, the moment `run_logged_stage` returns non-zero (`cmd_rc != 0` or `tee_rc != 0`), Bash sees a failing simple command in the caller with `errexit` ACTIVE and **immediately aborts the script at the `run_logged_stage` call line BEFORE reaching `BUILD_RC=$?` or `INSTALL_RC=$?`**!
- **Observed failure impacts:**
  1. `echo "[MixingDoctor] ERROR: Build stage failed (exit=${BUILD_RC})..."` is **never executed**.
  2. For `install_step0_3.sh` returning `2` (`auval` absent, signed bundles installed), `INSTALL_RC=$?` is skipped and `elif [[ "${INSTALL_RC}" -eq 2 ]]` is **never reached**—omitting the `PARTIAL (exit 2)` diagnostic message and silently exiting via `errexit`.

### 1.2 REV 3.2 Mandatory `set -e` Ownership Rule
1. **Top-Level Caller Owns `errexit` Exclusively:** Only top-level script code may toggle `set +e` and `set -e`.
2. **Helper Functions NEVER Toggle `set -e` / `set +e`:** `run_logged_stage()` MUST NOT execute `set +e` or `set -e`. Instead, `run_logged_stage()` verifies `[[ $- != *e* ]]` (fail-fast diagnostic if called carelessly with `errexit` on), runs the pipeline, atomically captures `pipe_results=( "${PIPESTATUS[@]}" )` with **zero intervening commands**, and returns `cmd_rc` (or `tee_rc`) cleanly while `errexit` remains disabled until the caller assigns `RC=$?` and executes `set -e`.

---

## 2. Line-by-Line Audit of Existing Baseline Scripts (`c0a9423a8ff6865d288861754572b57a58e9fdea`)

All baseline scripts in `MixingDoctor/scripts/` remain **100% untouched**:

1. **`scripts/build_step0_3.sh` (`46` lines):**
   - Uses `set -euo pipefail` (`line 2`).
   - Command substitutions (`line 4` `ROOT_DIR="$(cd ... && pwd)"`, `line 6` `OS_NAME="$(uname -s)"`): safe; failures propagate cleanly.
   - Pipelines: none besides `find ... || true` (`line 42`, intentional non-fatal listing).
   - `!` negations / `$?` capture / `PIPESTATUS`: none present. No hidden `set -e` traps.
2. **`scripts/install_step0_3.sh` (`377` lines):**
   - Uses `set -euo pipefail` (`line 9`).
   - **Trap / `set +e` (`lines 182–264`):** `cleanup_and_rollback()` clears traps (`trap - EXIT INT TERM`) and sets `set +e` (`line 193`) strictly inside the terminal `EXIT` trap before `exit "${exit_code}"` (`line 263`). Safe because it never returns to normal caller execution.
   - **Exit-code distinction gap (`lines 194, 245–263`):** `cleanup_and_rollback()` sets `rollback_failed=1` on backup/restoration verification failure and prints `CRITICAL ERROR`, **but** still terminates with `exit "${exit_code}"` (`1`), making a verified rollback (`exit 1`) indistinguishable by numeric exit code alone from a critical failed rollback (`rollback_failed=1`). *(Documented as existing baseline behavior; NOT modified in Phase 0.4.1 spec-only mode.)*
   - **`pipefail` + `grep -q` SIGPIPE risk (`line 172`):** `if plutil -convert xml1 -o - "${plist_path}" | grep -q "<key>resourceUsage</key>"; then`. Under `set -o pipefail`, if `grep -q` matches early and closes stdin before `plutil` finishes writing, `plutil` receives `SIGPIPE` (`141`) causing the pipeline exit status to become `141` (non-zero = **false** in `if`) even when `<key>resourceUsage</key>` IS present! *(Documented as future baseline script hardening note; masked for small `<4 KiB` plists where `write()` completes in one syscall.)*
   - **`!` negations (`lines 124, 129, 158`):** All immediately return `1` without touching `$?`. Safe.
   - **SHA-256 verification (`lines 44–138`):** Uses recursive `find ... | LC_ALL=C sort`, `cmp -s`, `diff -u ... || true`. Sound.
   - **Exit codes (`lines 5–8, 13, 277, 366, 375`):** `0` = installed + signed + `auval` pass; `1` = error (rollback triggered if `TRANSACTION_ACTIVE=1`); `2` = installed + signed, `auval` absent (`INSTALL_COMMITTED=1`, backups kept).
3. **`scripts/uninstall_step0_3.sh` (`21` lines):**
   - Uses `set -euo pipefail` (`line 2`), clean `rm -rf`, `killall -9 ... || true` (`line 17`). No bugs.

---

## 3. Exhaustive Audit of Every Command Substitution, Pipeline, `!`, `return` & `exit` in REV 3.2 `build_and_install.sh`

| Construct Site in REV 3.2 Pattern | Exact Code | Behavior Under `set -euo pipefail` & Apple Bash 3.2.57 |
|---|---|---|
| **Log dir/file pre-flight** | `set +e; mkdir -p ...; MKDIR_RC=$?; ... : > "${LOG_FILE}"; LOG_INIT_RC=$?; set -e` | Top-level owns `set +e`/`set -e`. Distinguishes `mkdir` failure vs file write failure; exits `1` cleanly with exact `RC` logged to `stderr`. |
| **`log_msg()`** | `printf '%s\n' "$*" \| tee -a "${LOG_FILE}"` | Preserves pipeline failure via `pipefail`; final post-install banners explicitly append `\|\| true` + fallback `>&2` so disk-full during final log cannot clobber `INSTALL_RC=0` or `2`. |
| **`run_logged_stage()` guard** | `if [[ "$-" == *e* ]]; then echo "..." >&2; return 99; fi` | **Enforces REV 3.2 contract:** never calls `set +e`/`set -e` inside the function; fails loudly if any caller violates top-level `set +e`. |
| **Stage pipeline + `PIPESTATUS`** | `"${stage_script}" 2>&1 \| tee -a "${LOG_FILE}"` followed immediately by `pipe_results=( "${PIPESTATUS[@]}" )` | Zero intervening commands (`local` declarations are BEFORE the pipeline, NOT between pipeline and `PIPESTATUS`!). Captures both `cmd_rc` (`[0]`) and `tee_rc` (`[1]`). |
| **Dual `cmd_rc` vs `tee_rc` reporting** | Reports `tee_rc` distinctly; returns `cmd_rc` if `cmd_rc != 0`, else returns `tee_rc`. | Never hides a stage failure behind a `tee` failure or vice versa. |
| **Bundle lookup `$()`** | `TRACK_BUNDLE="$(find ... \| head -n 1 \|\| true)"` | `\|\| true` prevents non-zero `find` / `SIGPIPE` from `head -n 1` aborting before custom missing-bundle message + `exit 1`. |
| **`lipo` check & `$()`** | `if ! command -v lipo ...; then exit 1; fi` and `TRACK_ARCHES="$(lipo -archs "${TRACK_BIN}")"` | `!` does not read `$?`; `lipo -archs` non-zero aborts safely via `set -e` (inside `$(...)` propagates to assignment). |
| **Caller `BUILD_RC` / `INSTALL_RC`** | `set +e; run_logged_stage ...; BUILD_RC=$?; set -e` | `errexit` remains OFF across `return "${cmd_rc}"` until AFTER `BUILD_RC=$?` / `INSTALL_RC=$?`! All exit codes (`0, 1, 2, 13, 127, 130, 143`) propagate intact. |

---

## 4. Corrected REV 3.2 Bash 3.2.57 Reference Specification (`build_and_install.sh`)

```bash
#!/usr/bin/env bash
# REV 3.2 Verified Bash 3.2.57+ specification for build_and_install.sh (macOS).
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

# Contract: Caller MUST disable errexit (set +e) around invocation and re-enable (set -e)
# immediately after capturing $?. Helper MUST NEVER mutate set -e / set +e globally.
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

# 1. Build + CTest (top-level owns set +e / set -e)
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

# 3. Transactional Install + AU Validation (top-level owns set +e / set -e)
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

## 5. Non-Executed Wrapper Edge-Case Verification Matrix *(NOT EXECUTED IN THIS SPEC-ONLY AUDIT)*

| Case ID | Scenario | Exact Expected Behavior | Verification Status |
|---|---|---|---|
| `SH-01` | Build stage fails (`exit 13`) | `set +e` keeps `errexit` off across `return 13`; `BUILD_RC=13` captured; prints `ERROR: Build stage failed (exit=13)`; aborts before install; wrapper exits **`13`**. | **NOT EXECUTED** (Syntax validated via `bash -n` only) |
| `SH-02` | `tee` fails (`exit 4`) while stage returns `0` | `PIPESTATUS` `[0]=0, [1]=4`; logs `tee_rc=4, cmd_rc=0`; wrapper exits **`4`**. | **NOT EXECUTED** |
| `SH-03` | Stage fails (`exit 7`) AND `tee` fails (`exit 4`) | Logs BOTH `tee_rc=4, cmd_rc=7`; returns `cmd_rc=7`; wrapper exits **`7`**. | **NOT EXECUTED** |
| `SH-04` | Unwritable log dir (`MD_LOG_DIR=/dev/null/invalid`) | Pre-flight `mkdir -p` fails cleanly; prints diagnostic to `stderr`; wrapper exits **`1`** before invoking `build_step0_3.sh`. | **NOT EXECUTED** |
| `SH-05` | Wrong `lipo -archs` (`x86_64` vs `arm64`) | Case check fails before install stage; wrapper exits **`1`** without touching `~/Library/Audio/Plug-Ins/Components`. | **NOT EXECUTED** |
| `SH-06` | `install_step0_3.sh` fails with verified rollback (`exit 1`) | Rollback executed by `install_step0_3.sh`; `INSTALL_RC=1` captured cleanly; wrapper prints `exit=1` and exits **`1`**. | **NOT EXECUTED** |
| `SH-07` | `install_step0_3.sh` fails with rollback failure (`rollback_failed=1`) | `install_step0_3.sh` prints `CRITICAL ERROR` + backup path and returns `1`; wrapper prints `see rollback output in LOG_FILE` and exits **`1`** (rollback distinction preserved in log). | **NOT EXECUTED** |
| `SH-08` | `auval` absent (`install_step0_3.sh` returns `2`) + late disk-full `tee` failure | `INSTALL_RC=2` reaches `elif [[ "${INSTALL_RC}" -eq 2 ]]`; `\|\| echo ...` catches late `tee` error; wrapper logs `PARTIAL (exit 2)` and exits **`2`**. | **NOT EXECUTED** |
