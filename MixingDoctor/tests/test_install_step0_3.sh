#!/usr/bin/env bash
# Simulated transactional installer tests for scripts/install_step0_3.sh.
# Uses mocked macOS tools (uname, ditto, file, plutil, codesign, killall, auval)
# to exercise staging, SHA-256 backup integrity, rollback, signals, missing auval,
# and space paths.
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
INSTALL_SCRIPT="${ROOT_DIR}/scripts/install_step0_3.sh"

bash -n "${INSTALL_SCRIPT}"

TMP_BASE="$(mktemp -d)"
cleanup() {
  rm -rf "${TMP_BASE}"
}
trap cleanup EXIT

# Copy project subset with spaces in path to verify quoting
WORK_ROOT="${TMP_BASE}/Work Space/Mixing Doctor"
mkdir -p "${WORK_ROOT}/scripts" \
         "${WORK_ROOT}/build/plugins/Track/AU/MIXING DOCTOR TRACK.component/Contents/MacOS" \
         "${WORK_ROOT}/build/plugins/Master/AU/MIXING DOCTOR MASTER.component/Contents/MacOS"
cp "${INSTALL_SCRIPT}" "${WORK_ROOT}/scripts/install_step0_3.sh"
chmod +x "${WORK_ROOT}/scripts/install_step0_3.sh"

printf 'NEW_TRACK_V2' > "${WORK_ROOT}/build/plugins/Track/AU/MIXING DOCTOR TRACK.component/Contents/MacOS/MIXING DOCTOR TRACK"
printf 'NEW_MASTER_V2' > "${WORK_ROOT}/build/plugins/Master/AU/MIXING DOCTOR MASTER.component/Contents/MacOS/MIXING DOCTOR MASTER"
printf '<plist><dict><key>CFBundleName</key><string>MD Track</string></dict></plist>\n' > "${WORK_ROOT}/build/plugins/Track/AU/MIXING DOCTOR TRACK.component/Contents/Info.plist"
printf '<plist><dict><key>CFBundleName</key><string>MD Master</string></dict></plist>\n' > "${WORK_ROOT}/build/plugins/Master/AU/MIXING DOCTOR MASTER.component/Contents/Info.plist"

MOCK_BIN="${TMP_BASE}/mock bin"
mkdir -p "${MOCK_BIN}"

cat > "${MOCK_BIN}/uname" << 'SH'
#!/usr/bin/env bash
if [[ "${1:-}" == "-s" ]]; then echo "Darwin"; else /usr/bin/uname "$@"; fi
SH

cat > "${MOCK_BIN}/file" << 'SH'
#!/usr/bin/env bash
echo "Mach-O 64-bit bundle arm64"
SH

cat > "${MOCK_BIN}/plutil" << 'SH'
#!/usr/bin/env bash
if [[ "${1:-}" == "-lint" ]]; then
  exit 0
fi
cat "${@: -1}"
SH

cat > "${MOCK_BIN}/killall" << 'SH'
#!/usr/bin/env bash
exit 0
SH

cat > "${MOCK_BIN}/ditto" << 'SH'
#!/usr/bin/env bash
src="$1"
dst="$2"
if [[ "${FAIL_INSTALL_TRACK:-0}" == "1" && "${src}" == *"md_install_stage"* && "${dst}" == *"/Components/MIXING DOCTOR TRACK.component" ]]; then
  echo "SIMULATED_FAIL_INSTALL_TRACK" >&2
  exit 1
fi
if [[ "${FAIL_INSTALL_MASTER:-0}" == "1" && "${src}" == *"md_install_stage"* && "${dst}" == *"/Components/MIXING DOCTOR MASTER.component" ]]; then
  echo "SIMULATED_FAIL_INSTALL_MASTER" >&2
  exit 1
fi
if [[ "${FAIL_ROLLBACK_MASTER:-0}" == "1" && "${src}" == *"/MixingDoctor-Backups/"*"/MIXING DOCTOR MASTER.component" ]]; then
  echo "SIMULATED_FAIL_ROLLBACK_MASTER" >&2
  exit 1
fi
mkdir -p "${dst}"
cp -a "${src}/." "${dst}/"
if [[ "${CORRUPT_BACKUP_COPY:-0}" == "1" && "${src}" == *"/Components/MIXING DOCTOR TRACK.component" && "${dst}" == *"/MixingDoctor-Backups/"* ]]; then
  # Corrupt a resource file inside the backup copy to test SHA-256 manifest verification
  printf 'CORRUPTED_EXTRA_BYTE' >> "${dst}/Contents/Resources/extra.dat"
fi
if [[ "${TRUNCATE_RESTORED_TRACK:-0}" == "1" && "${src}" == *"/MixingDoctor-Backups/"*"/MIXING DOCTOR TRACK.component" && "${dst}" == *"/Components/MIXING DOCTOR TRACK.component" ]]; then
  : > "${dst}/Contents/Resources/extra.dat"
fi
SH

cat > "${MOCK_BIN}/codesign" << 'SH'
#!/usr/bin/env bash
target="${@: -1}"
if [[ "${FAIL_POST_VERIFY:-0}" == "1" && "${1:-}" == "--verify" && "${target}" == *"/Components/MIXING DOCTOR MASTER.component" ]]; then
  echo "SIMULATED_FAIL_POST_VERIFY" >&2
  exit 1
fi
exit 0
SH

cat > "${MOCK_BIN}/auval" << 'SH'
#!/usr/bin/env bash
if [[ -n "${AUVAL_DELAY_SEC:-}" ]]; then
  sleep "${AUVAL_DELAY_SEC}"
fi
if [[ "${FAIL_AUVAL_TRACK:-0}" == "1" && "$*" == *"Mdtr"* ]]; then
  echo "SIMULATED_FAIL_AUVAL_TRACK" >&2
  exit 1
fi
if [[ "${FAIL_AUVAL_MASTER:-0}" == "1" && "$*" == *"Mdms"* ]]; then
  echo "SIMULATED_FAIL_AUVAL_MASTER" >&2
  exit 1
fi
exit 0
SH

chmod +x "${MOCK_BIN}/"*

PASS_CNT=0
FAIL_CNT=0

seed_both_v1() {
  local home_dir="$1"
  rm -rf "${home_dir}"
  mkdir -p "${home_dir}/Library/Audio/Plug-Ins/Components/MIXING DOCTOR TRACK.component/Contents/MacOS" \
           "${home_dir}/Library/Audio/Plug-Ins/Components/MIXING DOCTOR TRACK.component/Contents/Resources" \
           "${home_dir}/Library/Audio/Plug-Ins/Components/MIXING DOCTOR MASTER.component/Contents/MacOS"
  printf 'OLD_TRACK_V1' > "${home_dir}/Library/Audio/Plug-Ins/Components/MIXING DOCTOR TRACK.component/Contents/MacOS/MIXING DOCTOR TRACK"
  printf 'RESOURCE_PAYLOAD_V1' > "${home_dir}/Library/Audio/Plug-Ins/Components/MIXING DOCTOR TRACK.component/Contents/Resources/extra.dat"
  printf 'OLD_MASTER_V1' > "${home_dir}/Library/Audio/Plug-Ins/Components/MIXING DOCTOR MASTER.component/Contents/MacOS/MIXING DOCTOR MASTER"
  # Old plist intentionally includes resourceUsage to verify upgrade backups tolerate legacy plists
  printf '<plist><dict><key>resourceUsage</key><dict/></dict></plist>\n' > "${home_dir}/Library/Audio/Plug-Ins/Components/MIXING DOCTOR TRACK.component/Contents/Info.plist"
  printf '<plist><dict><key>resourceUsage</key><dict/></dict></plist>\n' > "${home_dir}/Library/Audio/Plug-Ins/Components/MIXING DOCTOR MASTER.component/Contents/Info.plist"
}

assert_both_v1() {
  local home_dir="$1"
  local t_bin="${home_dir}/Library/Audio/Plug-Ins/Components/MIXING DOCTOR TRACK.component/Contents/MacOS/MIXING DOCTOR TRACK"
  local m_bin="${home_dir}/Library/Audio/Plug-Ins/Components/MIXING DOCTOR MASTER.component/Contents/MacOS/MIXING DOCTOR MASTER"
  local t_res="${home_dir}/Library/Audio/Plug-Ins/Components/MIXING DOCTOR TRACK.component/Contents/Resources/extra.dat"
  [[ "$(cat "${t_bin}")" == "OLD_TRACK_V1" ]] && \
  [[ "$(cat "${m_bin}")" == "OLD_MASTER_V1" ]] && \
  [[ "$(cat "${t_res}")" == "RESOURCE_PAYLOAD_V1" ]]
}

run_case() {
  local name="$1"
  shift
  if "$@"; then
    echo "[PASS] ${name}"
    PASS_CNT=$((PASS_CNT + 1))
  else
    echo "[FAIL] ${name}" >&2
    FAIL_CNT=$((FAIL_CNT + 1))
  fi
}

case_fail_track_install() {
  local h="${TMP_BASE}/home 1" t="${TMP_BASE}/tmp 1"
  mkdir -p "${t}"
  seed_both_v1 "${h}"
  ! HOME="${h}" TMPDIR="${t}" PATH="${MOCK_BIN}:$PATH" FAIL_INSTALL_TRACK=1 \
    bash "${WORK_ROOT}/scripts/install_step0_3.sh" >/dev/null 2>&1 || return 1
  assert_both_v1 "${h}" && [[ -z "$(ls -A "${t}")" ]]
}

case_fail_master_install() {
  local h="${TMP_BASE}/home 2" t="${TMP_BASE}/tmp 2"
  mkdir -p "${t}"
  seed_both_v1 "${h}"
  ! HOME="${h}" TMPDIR="${t}" PATH="${MOCK_BIN}:$PATH" FAIL_INSTALL_MASTER=1 \
    bash "${WORK_ROOT}/scripts/install_step0_3.sh" >/dev/null 2>&1 || return 1
  assert_both_v1 "${h}" && [[ -z "$(ls -A "${t}")" ]]
}

case_fail_post_verify() {
  local h="${TMP_BASE}/home 3" t="${TMP_BASE}/tmp 3"
  mkdir -p "${t}"
  seed_both_v1 "${h}"
  ! HOME="${h}" TMPDIR="${t}" PATH="${MOCK_BIN}:$PATH" FAIL_POST_VERIFY=1 \
    bash "${WORK_ROOT}/scripts/install_step0_3.sh" >/dev/null 2>&1 || return 1
  assert_both_v1 "${h}" && [[ -z "$(ls -A "${t}")" ]]
}

case_fail_auval_track() {
  local h="${TMP_BASE}/home 4" t="${TMP_BASE}/tmp 4"
  mkdir -p "${t}"
  seed_both_v1 "${h}"
  ! HOME="${h}" TMPDIR="${t}" PATH="${MOCK_BIN}:$PATH" FAIL_AUVAL_TRACK=1 \
    bash "${WORK_ROOT}/scripts/install_step0_3.sh" >/dev/null 2>&1 || return 1
  assert_both_v1 "${h}" && [[ -z "$(ls -A "${t}")" ]]
}

case_fail_auval_master() {
  local h="${TMP_BASE}/home 5" t="${TMP_BASE}/tmp 5"
  mkdir -p "${t}"
  seed_both_v1 "${h}"
  ! HOME="${h}" TMPDIR="${t}" PATH="${MOCK_BIN}:$PATH" FAIL_AUVAL_MASTER=1 \
    bash "${WORK_ROOT}/scripts/install_step0_3.sh" >/dev/null 2>&1 || return 1
  assert_both_v1 "${h}" && [[ -z "$(ls -A "${t}")" ]]
}

case_signal_during_install() {
  local sig="$1" expected_rc="$2" idx="$3"
  local h="${TMP_BASE}/home sig_${idx}" t="${TMP_BASE}/tmp sig_${idx}" log="${TMP_BASE}/sig_${idx}.log"
  mkdir -p "${t}"
  seed_both_v1 "${h}"
  local rc=0
  HOME="${h}" TMPDIR="${t}" PATH="${MOCK_BIN}:$PATH" AUVAL_DELAY_SEC=1 \
  python3 - "${WORK_ROOT}/scripts/install_step0_3.sh" "${log}" "${sig}" << 'PY' || rc=$?
import os, signal, subprocess, sys, time

script, log_path, sig_name = sys.argv[1], sys.argv[2], sys.argv[3]
sig_num = getattr(signal, f"SIG{sig_name}")

def reset_sigs():
    signal.signal(signal.SIGINT, signal.SIG_DFL)
    signal.signal(signal.SIGTERM, signal.SIG_DFL)

with open(log_path, "w") as lf:
    proc = subprocess.Popen(
        ["bash", script],
        stdout=lf,
        stderr=subprocess.STDOUT,
        preexec_fn=reset_sigs,
    )
    deadline = time.monotonic() + 5.0
    while time.monotonic() < deadline:
        try:
            with open(log_path, "r") as rf:
                if "Validating MIXING DOCTOR" in rf.read():
                    break
        except OSError:
            pass
        time.sleep(0.05)
    proc.send_signal(sig_num)
    sys.exit(proc.wait())
PY
  [[ "${rc}" -eq "${expected_rc}" ]] && assert_both_v1 "${h}" && [[ -z "$(ls -A "${t}")" ]]
}

case_only_one_prev_existed() {
  local h="${TMP_BASE}/home 8" t="${TMP_BASE}/tmp 8"
  mkdir -p "${t}"
  mkdir -p "${h}/Library/Audio/Plug-Ins/Components/MIXING DOCTOR TRACK.component/Contents/MacOS"
  printf 'OLD_TRACK_ONLY' > "${h}/Library/Audio/Plug-Ins/Components/MIXING DOCTOR TRACK.component/Contents/MacOS/MIXING DOCTOR TRACK"
  printf '<plist><dict><key>CFBundleName</key><string>Old</string></dict></plist>\n' > "${h}/Library/Audio/Plug-Ins/Components/MIXING DOCTOR TRACK.component/Contents/Info.plist"
  ! HOME="${h}" TMPDIR="${t}" PATH="${MOCK_BIN}:$PATH" FAIL_AUVAL_MASTER=1 \
    bash "${WORK_ROOT}/scripts/install_step0_3.sh" >/dev/null 2>&1 || return 1
  [[ "$(cat "${h}/Library/Audio/Plug-Ins/Components/MIXING DOCTOR TRACK.component/Contents/MacOS/MIXING DOCTOR TRACK")" == "OLD_TRACK_ONLY" ]] && \
  [[ ! -e "${h}/Library/Audio/Plug-Ins/Components/MIXING DOCTOR MASTER.component" ]] && \
  [[ -z "$(ls -A "${t}")" ]]
}

case_rollback_failure_reporting() {
  local h="${TMP_BASE}/home 9" t="${TMP_BASE}/tmp 9" log="${TMP_BASE}/rb_fail.log"
  mkdir -p "${t}"
  seed_both_v1 "${h}"
  ! HOME="${h}" TMPDIR="${t}" PATH="${MOCK_BIN}:$PATH" FAIL_AUVAL_MASTER=1 FAIL_ROLLBACK_MASTER=1 \
    bash "${WORK_ROOT}/scripts/install_step0_3.sh" >"${log}" 2>&1 || return 1
  grep -q "CRITICAL ERROR: Rollback failed" "${log}" && \
  grep -q "Backup preserved for manual recovery" "${log}" && \
  [[ -d "${h}/Library/Audio/Plug-Ins/MixingDoctor-Backups" ]] && \
  [[ -n "$(ls -A "${h}/Library/Audio/Plug-Ins/MixingDoctor-Backups")" ]]
}

case_happy_upgrade_and_preserve_backup() {
  local h="${TMP_BASE}/home 10" t="${TMP_BASE}/tmp 10"
  mkdir -p "${t}"
  seed_both_v1 "${h}"
  HOME="${h}" TMPDIR="${t}" PATH="${MOCK_BIN}:$PATH" \
    bash "${WORK_ROOT}/scripts/install_step0_3.sh" >/dev/null 2>&1
  [[ "$(cat "${h}/Library/Audio/Plug-Ins/Components/MIXING DOCTOR TRACK.component/Contents/MacOS/MIXING DOCTOR TRACK")" == "NEW_TRACK_V2" ]] && \
  [[ "$(cat "${h}/Library/Audio/Plug-Ins/Components/MIXING DOCTOR MASTER.component/Contents/MacOS/MIXING DOCTOR MASTER")" == "NEW_MASTER_V2" ]] && \
  [[ -n "$(ls -A "${h}/Library/Audio/Plug-Ins/MixingDoctor-Backups")" ]] && \
  [[ -z "$(ls -A "${t}")" ]]
}

case_backup_integrity_failure_aborts_before_mutation() {
  local h="${TMP_BASE}/home 11" t="${TMP_BASE}/tmp 11" log="${TMP_BASE}/bkp_fail.log"
  mkdir -p "${t}"
  seed_both_v1 "${h}"
  ! HOME="${h}" TMPDIR="${t}" PATH="${MOCK_BIN}:$PATH" CORRUPT_BACKUP_COPY=1 \
    bash "${WORK_ROOT}/scripts/install_step0_3.sh" >"${log}" 2>&1 || return 1
  grep -q "Recursive SHA-256 manifest mismatch" "${log}" && \
  assert_both_v1 "${h}" && \
  [[ -z "$(ls -A "${t}")" ]]
}

case_rollback_integrity_failure_emits_critical_error() {
  local h="${TMP_BASE}/home 12" t="${TMP_BASE}/tmp 12" log="${TMP_BASE}/rb_sha_fail.log"
  mkdir -p "${t}"
  seed_both_v1 "${h}"
  ! HOME="${h}" TMPDIR="${t}" PATH="${MOCK_BIN}:$PATH" FAIL_AUVAL_MASTER=1 TRUNCATE_RESTORED_TRACK=1 \
    bash "${WORK_ROOT}/scripts/install_step0_3.sh" >"${log}" 2>&1 || return 1
  grep -q "Recursive SHA-256 manifest mismatch" "${log}" && \
  grep -q "CRITICAL ERROR: Rollback failed" "${log}" && \
  [[ -z "$(ls -A "${t}")" ]]
}

case_missing_auval_reports_explicit_status() {
  local h="${TMP_BASE}/home 13" t="${TMP_BASE}/tmp 13" log="${TMP_BASE}/no_auval.log"
  local no_auval_bin="${TMP_BASE}/mock bin no auval"
  mkdir -p "${t}" "${no_auval_bin}"
  cp -a "${MOCK_BIN}/." "${no_auval_bin}/"
  rm -f "${no_auval_bin}/auval"
  # Also link standard system utilities needed by script without exposing real auval
  for tool in bash mkdir cp rm mv ditto find head grep awk sort wc tr cmp diff mktemp chmod cat dirname uname shasum sha256sum openssl readlink date sleep; do
    if command -v "${tool}" >/dev/null 2>&1 && [[ ! -e "${no_auval_bin}/${tool}" ]]; then
      ln -s "$(command -v "${tool}")" "${no_auval_bin}/${tool}"
    fi
  done

  seed_both_v1 "${h}"
  local rc=0
  HOME="${h}" TMPDIR="${t}" PATH="${no_auval_bin}" \
    bash "${WORK_ROOT}/scripts/install_step0_3.sh" >"${log}" 2>&1 || rc=$?
  [[ "${rc}" -eq 2 ]] && \
  grep -q "INSTALLED — AU VALIDATION NOT PERFORMED" "${log}" && \
  [[ "$(cat "${h}/Library/Audio/Plug-Ins/Components/MIXING DOCTOR TRACK.component/Contents/MacOS/MIXING DOCTOR TRACK")" == "NEW_TRACK_V2" ]] && \
  [[ "$(cat "${h}/Library/Audio/Plug-Ins/Components/MIXING DOCTOR MASTER.component/Contents/MacOS/MIXING DOCTOR MASTER")" == "NEW_MASTER_V2" ]] && \
  [[ -n "$(ls -A "${h}/Library/Audio/Plug-Ins/MixingDoctor-Backups")" ]] && \
  [[ -z "$(ls -A "${t}")" ]]
}

run_case "1. Failure during TRACK installation restores both v1 bundles" case_fail_track_install
run_case "2. Failure during MASTER installation restores both v1 bundles" case_fail_master_install
run_case "3. Failure during post-install codesign verify restores both v1 bundles" case_fail_post_verify
run_case "4. Failure during TRACK auval restores both v1 bundles" case_fail_auval_track
run_case "5. Failure during MASTER auval restores both v1 bundles" case_fail_auval_master
run_case "6. SIGINT during installation exits 130 and rolls back" case_signal_during_install INT 130 1
run_case "7. SIGTERM during installation exits 143 and rolls back" case_signal_during_install TERM 143 2
run_case "8. Rollback when only TRACK previously existed restores TRACK and removes MASTER" case_only_one_prev_existed
run_case "9. Rollback failure emits CRITICAL ERROR and preserves backup directory" case_rollback_failure_reporting
run_case "10. Happy-path upgrade preserves backup directory and cleans staging" case_happy_upgrade_and_preserve_backup
run_case "11. Backup SHA-256 integrity failure aborts BEFORE mutating Components" case_backup_integrity_failure_aborts_before_mutation
run_case "12. Truncated restored file during rollback fails SHA-256 verification and emits CRITICAL ERROR" case_rollback_integrity_failure_emits_critical_error
run_case "13. Missing auval reports INSTALLED — AU VALIDATION NOT PERFORMED and exits 2" case_missing_auval_reports_explicit_status

echo "INSTALLER_TEST_SUMMARY: passed=${PASS_CNT} failed=${FAIL_CNT} (mocked macOS commands)"
[[ "${FAIL_CNT}" -eq 0 ]]
