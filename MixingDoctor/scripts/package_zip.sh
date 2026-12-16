#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT_ZIP="${1:-${ROOT_DIR}/../MIXING-DOCTOR-PHASE0.4.1-STEP2-LUFS-INTEGRATION-FINAL.zip}"

python3 - "${ROOT_DIR}" "${OUT_ZIP}" << 'PY'
import os
import sys
import zipfile

root_dir = os.path.abspath(sys.argv[1])
out_zip = os.path.abspath(sys.argv[2])
exclude_dirs = {"build", "build_manual", "_deps", ".git", "__pycache__"}

with zipfile.ZipFile(out_zip, "w", zipfile.ZIP_DEFLATED) as zf:
    for dirpath, dirnames, filenames in os.walk(root_dir):
        dirnames[:] = sorted(
            d for d in dirnames
            if d not in exclude_dirs and not d.startswith("build_manual") and not d.endswith(".component")
        )
        for fname in sorted(filenames):
            if fname.endswith((".zip", ".o", ".a")) or fname == ".DS_Store":
                continue
            full_path = os.path.join(dirpath, fname)
            rel_path = os.path.join("MixingDoctor", os.path.relpath(full_path, root_dir))
            zf.write(full_path, rel_path)

print(f"Created archive: {out_zip}")
PY
