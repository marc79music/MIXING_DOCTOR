# MIXING DOCTOR — Troubleshooting Guide (Phase 0 Step 0.3.2)

## 1. Logic Pro Does Not Show `MIXING DOCTOR TRACK` or `MASTER`
1. Verify bundles exist and contain valid Mach-O binaries:
   ```bash
   ls -la "${HOME}/Library/Audio/Plug-Ins/Components/MIXING DOCTOR"*
   file "${HOME}/Library/Audio/Plug-Ins/Components/MIXING DOCTOR TRACK.component/Contents/MacOS/MIXING DOCTOR TRACK"
   ```
2. Reset AU cache and re-validate:
   ```bash
   killall -9 AudioComponentRegistrar
   auval -v aufx Mdtr MxDr
   auval -v aufx Mdms MxDr
   ```
3. In Logic Pro: **Settings -> Plug-In Manager**, locate `MixingDoctor`, and click **Reset & Rescan Selection**.

## 2. `codesign` / Apple Silicon Quarantine or Load Failure
Local CMake builds should be signed (even ad-hoc) before loading in `AUHostingServiceXPC_arrow`:
```bash
codesign --force --deep --sign - "${HOME}/Library/Audio/Plug-Ins/Components/MIXING DOCTOR TRACK.component"
codesign --force --deep --sign - "${HOME}/Library/Audio/Plug-Ins/Components/MIXING DOCTOR MASTER.component"
```

## 3. MASTER Shows `GROUP CONFLICT`
- Only one active `MIXING DOCTOR MASTER` instance can bind a given `Group (1..4)` at a time (`flock()` exclusivity on `g<N>.lock`).
- Either remove the duplicate MASTER instance on that Group, or switch the second project's MASTER and all its TRACK plugins to another Group (`2`, `3`, or `4`).

## 4. MASTER Shows `PERMISSION ERROR` or `SOCKET ERROR`
- Check the `Diagnostic:` line inside MASTER UI.
- Inspect candidate directories:
  ```bash
  ls -ld "/tmp/md_$(id -u)" "${HOME}/Library/Caches/md"
  ```
- Remove stale leftover directories owned by another session or corrupted permissions:
  ```bash
  rm -rf "/tmp/md_$(id -u)" "${HOME}/Library/Caches/md"
  ```
- If `AUHostingServiceXPC_arrow` sandbox logs show `deny(1) file-write-create` or `network-bind` on all resolved directories, `AF_UNIX` outside an App Group container is restricted by the host sandbox profile; see `LOGIC_PRO_TESTING_GUIDE.md` Test 1.

## 5. TRACK Remains `RECONNECTING`
- Confirm `MIXING DOCTOR MASTER` is inserted and displays `IPC SERVER LISTENING`.
- Confirm both TRACK and MASTER use the **exact same valid Group (`1..4`)** (Phase 0.3.2 strictly rejects out-of-range group IDs with `SocketError` instead of silently clamping).
- Check active Unix sockets:
  ```bash
  lsof -U | grep -E "md_|MixingDoctor|g[1-4]\.sock"
  ```

## 6. CMake Fails Offline While Fetching JUCE 9.0.6
Clone JUCE `9.0.6` once manually and pass `MD_JUCE_PATH`:
```bash
git clone --branch 9.0.6 --depth 1 https://github.com/juce-framework/JUCE.git ~/src/JUCE-9.0.6
MD_JUCE_PATH=~/src/JUCE-9.0.6 ./scripts/build_step0_3.sh
```

## 7. Installer Exit Code `2` or Backup / Rollback Recovery
- **Exit code `2` (`INSTALLED — AU VALIDATION NOT PERFORMED`):** The bundles were staged, code-signed, installed, and verified, and prior backups were preserved, but `auval` was not found in `PATH`. On macOS, ensure `/usr/bin/auval` is available and run:
  ```bash
  auval -v aufx Mdtr MxDr
  auval -v aufx Mdms MxDr
  ```
- **Manual recovery from SHA-256 verified backups:** `install_step0_3.sh` preserves timestamped backups and `.manifest.sha256` files under `~/Library/Audio/Plug-Ins/MixingDoctor-Backups/<timestamp>-<pid>/`. If rollback reports a `CRITICAL ERROR`, inspect that folder and restore manually with `ditto`, then run `killall -9 AudioComponentRegistrar`.
- **Verify installer rollback logic without touching system bundles:** Run the 13-case mocked macOS test suite:
  ```bash
  bash tests/test_install_step0_3.sh
  ```
