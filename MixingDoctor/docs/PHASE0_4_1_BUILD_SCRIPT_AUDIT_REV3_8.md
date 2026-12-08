# MIXING DOCTOR — PHASE 0.4.1 BUILD & INSTALL SCRIPT AUDIT (REV 3.8)

- **Document ID:** `MD-PHASE-0.4.1-SCRIPT-REV3_8`
- **Revision / Date:** `REV 3.8` / `2026-12-08`
- **Repository:** `https://github.com/marc79music/MIXING_DOCTOR` (`branch: main`)
- **Baseline Implementation:** Phase 0 Step 0.3.3 FINAL (64/64 baseline files SHA-256 matched against `public/MixingDoctor-Phase0-Step0.3.3-FINAL.zip`)
- **Authorization Status:** **SPECIFICATION & AUDIT ONLY — ZERO FILES CREATED OR MODIFIED IN `MixingDoctor/scripts/`**

---

## 0. Epistemic Classification Ledger

Tags used exclusively across this document: `[EXISTING — SOURCE VERIFIED]`, `[PROPOSED — NOT IMPLEMENTED]`, `[MATHEMATICALLY DERIVED]`, `[OFFLINE CALCULATION EXECUTED]`, `[NOT EXECUTED]`, `[NOT TESTED]`, `[UNRESOLVED — IMPLEMENTATION BLOCKED]`.

---

## 1. Existing Repository Scripts Line-by-Line Audit `[EXISTING — SOURCE VERIFIED]`

Exact newline (`\n`) counts, SHA-256 digests, and `bash -n` syntax checks (`GNU bash, version 5.2.15(1)-release (x86_64-pc-linux-gnu)`) executed against unmodified workspace scripts (`REV 3.7` had miscounted `+1` line on all four scripts by including EOF after final newline):

| Script | Exact `\n` Lines | SHA-256 Digest (Verified vs. Baseline ZIP) | GNU Bash `5.2.15` `bash -n` | Line-by-Line Audit Findings |
|:---|---:|:---|:---|:---|
| `scripts/build_step0_3.sh` | `45` | `aa81d12bfc4e3b679d19f7c52bc0dfa0a7383b80c0940d430538cb6849395407` | `rc = 0` `[OFFLINE CALCULATION EXECUTED]` | Clean `set -euo pipefail`, `cmake --build`, `ctest`, safe `\|\| true` bundle search (line 42). |
| `scripts/install_step0_3.sh` | `376` | `c73aa152d014c98a93828b4b4d113ee9fa507c18ffaa1d1ef28b014318398c24` | `rc = 0` `[OFFLINE CALCULATION EXECUTED]` | Valid transactional staging & rollback; exits `0` (`auval` pass), `1` (fail/rollback), `2` (installed, no `auval`). **Two hardened defect observations logged:** (1) Line `172` `plutil ... \| grep -q` under `pipefail` risks `SIGPIPE` (`141`) on large plists when `grep -q` exits early; (2) Line `263` `exit "${exit_code}"` conflates rollback success vs. `rollback_failed=1` under exit code `1`. |
| `scripts/uninstall_step0_3.sh` | `20` | `21ef5cdfe4e3e0b0a06c65a388aa0621ad01bf11beb8924aea8a19554ddf67b3` | `rc = 0` `[OFFLINE CALCULATION EXECUTED]` | Clean `set -euo pipefail`, cleans AU components & `/tmp/md_${UID_NUM}` sockets. |
| `scripts/package_zip.sh` | `30` | `caf8adc42c479f368efdd47c28870d095cc6762ae532a697f7b3fc630ef621c0` | `rc = 0` `[OFFLINE CALCULATION EXECUTED]` | Clean deterministic ZIP exclusion rules. |

---

## 2. `build_and_install.sh` Wrapper Contract & Shell Environment Truth `[PROPOSED — NOT IMPLEMENTED]`

> **MANDATORY NOTICE: `REFERENCE EXAMPLE — NOT A REPOSITORY SCRIPT`**  
> `MixingDoctor/scripts/build_and_install.sh` **does NOT exist** in the repository baseline and MUST NOT be created during this audit.

1. **Shell-Global `set -e` Invariant:** Helper functions (`run_logged_stage`, `log_msg`) **MUST NEVER** call `set -e` or `set +e`. In Bash, `errexit` is shell-global; restoring `set -e` before `return` causes any non-zero helper return (`1`, `2`, `13`, `127`) to abort the caller *before* `RC=$?` can inspect it. `run_logged_stage` guards `[[ "$-" == *e* ]]` (returning `99`).
2. **Atomic `PIPESTATUS` Capture:** Immediately captures `pipe_results=( "${PIPESTATUS[@]}" )` after `"${stage_script}" 2>&1 | tee -a "${LOG_FILE}"` with zero intervening commands, evaluating both `cmd_rc` (`[0]`) and `tee_rc` (`[1]`), returning primary `cmd_rc` when non-zero or `tee_rc` on logging failure.
3. **Host Shell Limitation (`[NOT EXECUTED]`):** This Linux container runs **GNU bash `5.2.15(1)-release (x86_64-pc-linux-gnu)`**; syntax validation (`bash -n`) verifies grammatical validity under Bash 5.2.15 only. Runtime execution on macOS Apple Bash `3.2.57` (e.g., `set -u` empty array expansion edge cases, BSD `lipo`, `plutil`, `auval`) is **`[NOT EXECUTED]`**.

---

## 3. Edge-Case Verification Matrix (`SH-01` .. `SH-08`) `[NOT EXECUTED]`

| ID | Trigger / Mock | Expected Exit Code & Behavior | Execution Status |
|:---|:---|:---|:---|
| `SH-01` | Mock `build_step0_3.sh` exits `13` | `BUILD_RC=13` captured; logs failure; wrapper exits **`13`**. | `[NOT EXECUTED]` |
| `SH-02` | Mock `tee` exits `4` (`ENOSPC`), stage `0` | `pipe_results[1]=4`; logs `tee_rc=4, cmd_rc=0`; wrapper exits **`4`**. | `[NOT EXECUTED]` |
| `SH-03` | Stage exits `7`, `tee` exits `4` | Logs both; preserves primary failure `cmd_rc`; exits **`7`**. | `[NOT EXECUTED]` |
| `SH-04` | Unwritable `MD_LOG_DIR=/proc/invalid` | Pre-flight `LOG_INIT_RC != 0` aborts before build; exits **`1`**. | `[NOT EXECUTED]` |
| `SH-05` | Request `x86_64` on `arm64`-only build | `lipo -archs` detects missing slice; aborts before install; exits **`1`**. | `[NOT EXECUTED]` |
| `SH-06` | `install_step0_3.sh` fails & rolls back (`1`) | `INSTALL_RC=1` captured after `set +e`; exits **`1`**. | `[NOT EXECUTED]` |
| `SH-07` | Install fail + corrupted backup (`rollback_failed=1`) | Logs `CRITICAL ERROR`; returns exit code **`1`** (logged hardening observation on `:263`). | `[NOT EXECUTED]` |
| `SH-08` | `auval` missing on host (exit `2`) | Preserves non-fatal partial success `INSTALL_RC=2`; exits **`2`**. | `[NOT EXECUTED]` |

---

## 4. Frozen 39-Parameter Cross-Document Consistency Matrix

| # | Parameter | Authoritative Reconciled Value (REV 3.8) | Units | Epistemic Tag |
|:---|:---|:---|:---|:---|
| 1 | Baseline Upstream Commit Ref | `c0a9423a8ff6865d288861754572b57a58e9fdea` (64/64 ZIP SHA-256) | SHA / Hash | `[EXISTING — SOURCE VERIFIED]` |
| 2 | Local `.git` & Host Shell Env | `.git` absent (`exit 128`); container GNU bash `5.2.15` (no Apple Bash `3.2.57`) | Env | `[EXISTING — SOURCE VERIFIED]` |
| 3 | Supported Sample Rates | `44100, 48000, 88200, 96000, 176400, 192000` | Hz | `[EXISTING — SOURCE VERIFIED]` |
| 4 | Supported Channel Modes | Mono (`1`), Stereo (`2`), dynamic Mono ↔ Stereo | Channels | `[EXISTING — SOURCE VERIFIED]` |
| 5 | Audio Thread Algorithmic Latency | `0` (`setLatencySamples(0)`) | Samples | `[EXISTING — SOURCE VERIFIED]` |
| 6 | Host Callback Size Guarantee | `NO UNIVERSAL CALLBACK MAXIMUM OR MINIMUM ESTABLISHED` (`1..4096+`) | Samples | `[EXISTING — SOURCE VERIFIED]` |
| 7 | Callback Duration Extremes (78-Cell) | Logic live max `23.2200 ms` (`1024@44.1k`); offline `92.8798 ms` (`4096@44.1k`) | ms | `[MATHEMATICALLY DERIVED]` |
| 8 | Logic Pro 11 Callback Traces | Zero Phase 0.4.1 runtime traces (`min/max/histogram` specified only) | Status | `[NOT TESTED]` |
| 9 | Audio Ring Capacity (44.1 / 48 kHz) | `131,072` (`2^17`; `2.972 s` @ 44.1k; `2.731 s` @ 48k) | Frames | `[EXISTING — SOURCE VERIFIED]` |
| 10 | Audio Ring Capacity (88.2 / 96 kHz) | `262,144` (`2^18`; `2.972 s` @ 88.2k; `2.731 s` @ 96k) | Frames | `[EXISTING — SOURCE VERIFIED]` |
| 11 | Audio Ring Capacity (176.4 / 192 kHz) | `524,288` (`2^19`; `2.972 s` @ 176.4k; `2.731 s` @ 192k) | Frames | `[EXISTING — SOURCE VERIFIED]` |
| 12 | Descriptor Ring Capacity (`descRing_`) | `32,768` (`2^15`; `1,310,720 B` = `1.250 MiB`; `T_desc >= 2.731 s` for `N >= 16`) | Entries | `[PROPOSED — NOT IMPLEMENTED]` |
| 13 | `BlockDescriptor` Struct Size | `40` (`u64+u32+u16+u16+f64+f64+u64`) | Bytes | `[PROPOSED — NOT IMPLEMENTED]` |
| 14 | Callback Admission Policy | Option A (Atomic whole-callback admission + inline `pushBlockDouble`; `N=0` seqlock only) | Policy | `[PROPOSED — NOT IMPLEMENTED]` |
| 15 | Overflow & Drop Accounting | Drop-both atomically (`droppedSamples`, `droppedAudioCallbacks`, `discontinuityPending` on next admit) | Policy | `[PROPOSED — NOT IMPLEMENTED]` |
| 16 | SPSC Ring Ordering & Mismatch Guard | Producer `release` audio before `desc`; consumer `acquire` `desc` first; defensive reset on mismatch | Protocol | `[PROPOSED — NOT IMPLEMENTED]` |
| 17 | Discontinuity Strategy (`Strategy A`) | Clear K-wt, S3 (`31` biquads + phase), STFT (`fillPos=0`), TP delay, M/S, partial `100 ms`, EMA; keep $I$/LRA | Strategy | `[PROPOSED — NOT IMPLEMENTED]` |
| 18 | Live Transport Freshness Timeout | `150` (UI playhead TTL, orthogonal to historical eligibility) | ms | `[PROPOSED — NOT IMPLEMENTED]` |
| 19 | TRACK / MASTER Semantic Parity | Unified `BlockDescriptor` gating (`isPlaying && !isBypassed && !corrupt`); fixes `MasterRuntime:216,232,376` | Policy | `[PROPOSED — NOT IMPLEMENTED]` |
| 20 | Protocol V1 Compatibility | `Protocol.hpp` structs (`16/120/104/112/48/32 B`) preserved untouched; V2 deferred | Protocol | `[EXISTING — SOURCE VERIFIED]` |
| 21 | Integrated LUFS Window & Hop | `400 ms` (`0.4 Fs`) / `100 ms` (`0.1 Fs`), left-aligned `[j*Lh, j*Lh+Lw)`, partial `<400ms` dropped, `|J_abs|=0 -> -inf` | Time | `[MATHEMATICALLY DERIVED]` |
| 22 | LUFS Absolute & Relative Gates | `-70.0 LUFS` / `L_ungated - 10.0 LU` (`G_L = G_R = 1.0`, Mono `C=1`) | LUFS / LU | `[MATHEMATICALLY DERIVED]` |
| 23 | LUFS-01 Mixed Blocks & Baseline `I` | `-24.2206, -25.9245, -28.7681`; `Gamma_rel=-37.6220`; `|J_rel|=100`; `I=-23.0643` | LUFS | `[MATHEMATICALLY DERIVED]` |
| 24 | LUFS Boundary Shift Results (`LUFS-01..10`) | `LUFS-04`: `0.1077` (48k)/`0.1049` (44.1k); `LUFS-05`: `0.2989` (48k)/`0.2897` (44.1k); `LUFS-09`: `0.9648` (`3<=d<=4797`) | LU | `[OFFLINE CALCULATION EXECUTED]` |
| 25 | LRA Window, Hop & Relative Gate | `3.0 s` (`30` sub-blocks) / `100 ms` / `S_ungated - 20.0 LU` (EBU Tech 3342 v3.0) | Time / LU | `[MATHEMATICALLY DERIVED]` |
| 26 | LRA Percentile & Histogram Norm | `ceil(p*N)-1`; `1,800` bins (`[-70,+20]`, `0.05 LU`, `28,800 B`), pre-gated `>-70`, `Gamma_LRA,hist` bin-consistent | Index / Bins | `[MATHEMATICALLY DERIVED]` |
| 27 | LRA 16-Scenario Reconciled Bounds | `HistGam`: `MaxError=0.0399 LU`, `RMSE=0.0219 LU`; Hybrid straddling (`LRA-03`): `0.0899 LU` (`<=0.10 LU`) | LU | `[OFFLINE CALCULATION EXECUTED]` |
| 28 | True Peak Status & 45-Deg Math (`OD-5`) | `0.0000 dBTP` vs `-3.0103 dBFS` (`+3.0103 dB` overshoot); Table 4 48 literals missing | dBTP / dBFS | `[UNRESOLVED — IMPLEMENTATION BLOCKED]` |
| 29 | True Peak Complexity (Interp A vs B) | Interp A (48-tap 4-phase): `18.432 M MAC/s` (`36.864 MFLOP/s` @ 192k); Interp B overcount `73.728 M` | M MAC/s | `[MATHEMATICALLY DERIVED]` |
| 30 | S3 Frequency Span & BPF Bank (`OD-3`) | 9 bands (`m=-16..-8`): exact centers `25.12–158.49 Hz` (nominal `25–160 Hz`); `-3 dB` span `[22.39, 177.83] Hz` | Hz | `[MATHEMATICALLY DERIVED]` |
| 31 | S3 Decimation, LPF & Aliasing Bounds | `D in {16,32,64}`; 8th-ord Butter `300 Hz`; `k=1` `[2578.42,2934.08]`/`[2822.17,3177.83]` atten `>=149.53 dB`; `min(1-|p|)=0.00273` | Filter / dB | `[MATHEMATICALLY DERIVED]` |
| 32 | S3 LF CPU Reduction Ratio | `6.1060x` -> `6.11x` @ 192k (`51.840 M` vs `7.680 M + 0.810 M = 8.490 M MAC/s`) | Ratio | `[MATHEMATICALLY DERIVED]` |
| 33 | S3 Normative Disclaimer (Verbatim) | `« Ce banc IIR est une architecture d'analyse interne. Il ne revendique pas la conformité IEC 61260 Classe 1. »` | Text | `[PROPOSED — NOT IMPLEMENTED]` |
| 34 | STFT Architecture & First Principles | Dual-ch LUT 50%: `51.840 MFLOP/s` (`25.920 M MAC-eq/s`); Packed `L+iR` 50%: `27.648 MFLOP/s`; Baseline `0.3.3`: `35.135 MFLOP/s` | MFLOP/s | `[MATHEMATICALLY DERIVED]` |
| 35 | Total Active Worker DSP (@ 192 kHz) | `39.411 M MAC-eq/s` (`78.822 MFLOP/s`); `+TP Interp A = 57.843 M MAC-eq/s` (`27.315 M MAC-eq/s` packed) | MAC-eq / FLOP | `[MATHEMATICALLY DERIVED]` |
| 36 | Memory Budget Cat A / B / C (@ 192k) | Cat A: `4,259,848 B`; Cat B: `1,555,480 B`; Cat C: `8,192 B` | Bytes | `[MATHEMATICALLY DERIVED]` |
| 37 | Total RAM & 65-Inst Scaling (@ 192k) | `5,823,520 B` (`5.824 MB` / `5.554 MiB`); 65-inst `378,528,800 B` (`360.99 MiB`, `2.204%` / 16 GiB) | Bytes / MiB | `[MATHEMATICALLY DERIVED]` |
| 38 | Build & Install Script Audit Status | 4 scripts SHA-256 verified (`bash -n` rc 0 GNU 5.2.15); `install:172,263` logged; Apple Bash 3.2 & `SH-01..08` unrun | Shell | `[NOT EXECUTED]` |
| 39 | Hardware/Compliance & Final Verdict | Native arm64, Logic Pro 11, EBU WAV `[NOT TESTED]`; Apple Silicon CPU unmeasured; Verdict **B** | Verdict | `[UNRESOLVED — IMPLEMENTATION BLOCKED]` |

---
**END OF BUILD SCRIPT AUDIT REV 3.8**
