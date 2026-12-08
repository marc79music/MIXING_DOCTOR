# MIXING DOCTOR — PHASE 0.4.1 BUILD & INSTALL SCRIPT AUDIT (REV 3.7)

- **Document ID:** `MD-PHASE-0.4.1-SCRIPT-REV3_7`
- **Repository:** `https://github.com/marc79music/MIXING_DOCTOR` (`branch: main`)
- **Baseline Implementation:** Phase 0 Step 0.3.3 FINAL (64/64 non-doc files SHA-256 verified against `public/MixingDoctor-Phase0-Step0.3.3-FINAL.zip`)
- **Authorization Status:** **SPECIFICATION & AUDIT ONLY — ZERO FILES CREATED OR MODIFIED IN `MixingDoctor/scripts/`**

---

## 0. Epistemic Classification Ledger

- **`[EXISTING — SOURCE VERIFIED]`** *(Cat A)* — Audited directly in `MixingDoctor/scripts/{build_step0_3.sh, install_step0_3.sh, uninstall_step0_3.sh, package_zip.sh}`.
- **`[PROPOSED — NOT IMPLEMENTED]`** *(Cat F)* — Reference wrapper `build_and_install.sh` **does NOT exist** in `MixingDoctor/scripts/`.
- **`[OFFLINE SHELL CHECK — GNU BASH 5.2.15]`** *(Cat C)* — `bash -n` executed only under Linux GNU bash `5.2.15(1)-release (x86_64-pc-linux-gnu)`.
- **`[NOT EXECUTED]`** *(Cat D/E)* — Apple macOS Bash `3.2.57` execution and `SH-01..SH-08` runtime test harness NOT executed.

---

## 1. Existing Repository Scripts Line-by-Line Audit `[EXISTING — SOURCE VERIFIED]`

| Script | SHA-256 Digest (Verified vs. Baseline ZIP) | Findings |
|:---|:---|:---|
| `scripts/build_step0_3.sh` (46 lines) | `aa81d12bfc4e3b679d19f7c52bc0dfa0a7383b80c0940d430538cb6849395407` | Clean `set -euo pipefail`, `cmake --build`, `ctest`, safe `\|\| true` bundle find (line 42). |
| `scripts/install_step0_3.sh` (377 lines) | `c73aa152d014c98a93828b4b4d113ee9fa507c18ffaa1d1ef28b014318398c24` | Valid transactional staging & rollback; exits `0` (`auval` pass), `1` (fail/rollback), `2` (installed, no `auval`). **Two hardened observations logged for future phase:** (1) Line 172 `plutil ... \| grep -q` under `pipefail` risks `SIGPIPE` (`141`) on larger plists if `grep -q` closes early; (2) Line 263 `exit "${exit_code}"` returns `1` whether rollback succeeded or failed (`rollback_failed=1` logged only). |
| `scripts/uninstall_step0_3.sh` (21 lines) | `21ef5cdfe4e3e0b0a06c65a388aa0621ad01bf11beb8924aea8a19554ddf67b3` | Clean `set -euo pipefail`, cleans AU components & `/tmp/md_${UID_NUM}` sockets. |
| `scripts/package_zip.sh` (31 lines) | `caf8adc42c479f368efdd47c28870d095cc6762ae532a697f7b3fc630ef621c0` | Clean deterministic ZIP exclusion rules. |

---

## 2. `build_and_install.sh` Wrapper Contract & Environment Truth

> **MANDATORY NOTICE: `REFERENCE EXAMPLE — NOT A REPOSITORY SCRIPT`**  
> `MixingDoctor/scripts/build_and_install.sh` **does NOT exist** in the repository baseline and MUST NOT be created during this audit.

1. **Shell-Global `set -e` Invariant:** Helper functions (`run_logged_stage`, `log_msg`) **MUST NEVER** call `set -e` or `set +e`. In Bash, `errexit` is shell-global; restoring `set -e` before `return` causes any non-zero helper return (`1`, `2`, `13`, `127`) to abort the caller *before* `RC=$?` can inspect it. `run_logged_stage` guards `[[ "$-" == *e* ]]` (returning `99`).
2. **Atomic `PIPESTATUS` Capture:** Immediately captures `pipe_results=( "${PIPESTATUS[@]}" )` after `"${stage_script}" 2>&1 | tee -a "${LOG_FILE}"` with zero intervening commands, evaluating both `cmd_rc` (`[0]`) and `tee_rc` (`[1]`), returning primary `cmd_rc` when non-zero or `tee_rc` on logging failure.
3. **Host Shell Limitation:** REV 3.6 inaccurately implied Apple Bash `3.2.57` execution. This environment runs **GNU bash `5.2.15(1)-release`**; syntax validation (`bash -n`) proves grammatical validity under Bash 5.2.15 only. Runtime execution on macOS Apple Bash `3.2.57` is **`[NOT EXECUTED]`**.

---

## 3. Edge-Case Verification Matrix (`SH-01` .. `SH-08`) `[NOT EXECUTED]`

| ID | Trigger / Mock | Expected Exit Code & Behavior | Execution Status |
|:---|:---|:---|:---|
| `SH-01` | Mock `build_step0_3.sh` exits `13` | `BUILD_RC=13` captured; logs failure; wrapper exits **`13`**. | **`[NOT EXECUTED]`** |
| `SH-02` | Mock `tee` exits `4` (`ENOSPC`), stage `0` | `pipe_results[1]=4`; logs `tee_rc=4, cmd_rc=0`; wrapper exits **`4`**. | **`[NOT EXECUTED]`** |
| `SH-03` | Stage exits `7`, `tee` exits `4` | Logs both; preserves primary failure `cmd_rc`; exits **`7`**. | **`[NOT EXECUTED]`** |
| `SH-04` | Unwritable `MD_LOG_DIR=/proc/invalid` | Pre-flight `LOG_INIT_RC != 0` aborts before build; exits **`1`**. | **`[NOT EXECUTED]`** |
| `SH-05` | Request `x86_64` on `arm64`-only build | `lipo -archs` detects missing slice; aborts before install; exits **`1`**. | **`[NOT EXECUTED]`** |
| `SH-06` | `install_step0_3.sh` fails & rolls back (`1`) | `INSTALL_RC=1` captured after `set +e`; exits **`1`**. | **`[NOT EXECUTED]`** |
| `SH-07` | Install fail + corrupted backup (`rollback_failed=1`) | Logs `CRITICAL ERROR`; returns exit code **`1`**. | **`[NOT EXECUTED]`** |
| `SH-08` | `auval` missing on host (exit `2`) | Preserves non-fatal partial success `INSTALL_RC=2`; exits **`2`**. | **`[NOT EXECUTED]`** |

---
**END OF BUILD SCRIPT AUDIT REV 3.7**
