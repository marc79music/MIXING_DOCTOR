# MIXING DOCTOR — Logic Pro 11 Testing Guide (Phase 0.4.1 Step 3)

> **Important:** Phase 0.4.1 Step 3 (ITU-R BS.1770-4 True Peak `dBTP` engine and TRACK/MASTER integration, building on Step 1 & Step 2) has been compiled and verified on Linux against all automated DSP, real-time safety, lifecycle, concurrency, and installer suites, but has **NOT** yet been compiled or validated natively on Apple Silicon macOS with JUCE 9.0.6, `auval`, or Logic Pro 11. Native macOS and Logic Pro validation remains **PENDING MACOS VALIDATION**.

## Pre-Flight: AU Validation
Run in Terminal after `./scripts/install_step0_3.sh`:
```bash
auval -v aufx Mdtr MxDr
auval -v aufx Mdms MxDr
```
Verify `./scripts/install_step0_3.sh` exits `0` (not `2`) and both return `AU VALIDATION SUCCEEDED.`

---

## Test Matrix in Logic Pro 11 (Apple Silicon)

### Test 1: Process Topology & `AF_UNIX` Socket Permission Check
1. Open a new Logic Pro 11 project (48 kHz).
2. Insert **MIXING DOCTOR MASTER** (`Audio Units -> MixingDoctor -> MIXING DOCTOR MASTER`) on **Stereo Out**.
3. Check the MASTER UI:
   - **Expected PASS:** Server badge reads `IPC SERVER LISTENING`, `Socket:` displays `/tmp/md_<uid>/g1.sock` (or `~/Library/Caches/md/g1.sock`), and `Master PID:` shows a positive integer.
   - **Failure Gate (STOP):** If MASTER reads `PERMISSION ERROR` or `SOCKET ERROR`, inspect the `Diagnostic:` line in MASTER UI and run:
     ```bash
     pgrep -fl AUHostingService
     ls -la "/tmp/md_$(id -u)" "${HOME}/Library/Caches/md"
     log show --last 2m --predicate 'eventMessage CONTAINS "Sandbox" OR eventMessage CONTAINS "AUHostingService"'
     ```
     If `AUHostingServiceXPC_arrow` Seatbelt denies `bind()`/`connect()` on all three candidate paths (`/tmp/md_<uid>`, `~/Library/Caches/md`, `_CS_DARWIN_USER_TEMP_DIR/md`), **stop immediately** before implementing an alternative IPC mechanism (e.g., XPC Mach service / App Group container) and record the exact kernel/sandbox denial log.

### Test 2: TRACK-to-MASTER Discovery & Instantiation Order
1. **MASTER first, then TRACK:** With MASTER already on Stereo Out, insert **MIXING DOCTOR TRACK** on Track 1 (`Audio 1` or Instrument track).
   - **Expected:** Within `<= 1 s`, TRACK displays `CONNECTED TO MASTER` and `Master PID` matches MASTER; MASTER shows `1 TRACK CONNECTED` and lists Track 1.
   - Record `PID` shown on TRACK vs `Master PID` shown on MASTER (determines whether Logic hosted both in one `AUHostingServiceXPC_arrow` process or separate processes).
2. **TRACK first, then MASTER:** Remove MASTER, insert a second TRACK on Track 2. Confirm Track 1 & Track 2 show `RECONNECTING` and still pass audio transparently. Re-insert MASTER on Stereo Out -> confirm both TRACK instances automatically transition to `CONNECTED TO MASTER`.

### Test 3: Multiple TRACK Instances, Buses & Track Renaming
1. Insert TRACK on 4+ tracks (Audio, Software Instrument, Bus/Aux).
2. Rename Track 1 in Logic Pro -> confirm MASTER updates the display name (note: Logic updates `TrackProperties` when notified; if Logic delays `updateTrackProperties` until project/track edit settles, document the observed behavior).
3. Duplicate a track (`Cmd+D`) containing TRACK -> confirm MASTER displays both tracks cleanly with distinct UIDs (`#1` / `#2` disambiguation if same name).

### Test 4: Playback Start/Stop & Idle CPU Processing
1. Start playback -> verify `RMS L/R`, `Peak`, and `SIGNAL ACTIVE` / `LIVE` indicators update smoothly on both TRACK and MASTER with `Drops: 0`.
2. Stop playback and leave idle for >5 seconds -> confirm TRACK instances remain listed on MASTER (via 500 ms background heartbeats) rather than being pruned prematurely.
3. Resume playback -> confirm telemetry resumes immediately with `0` dropped audio samples.

### Test 5: Project Save, Close, Quit, and Reopen (Including Non-Default Group 2..4)
1. Set both MASTER and TRACK instances to **Group 3** (verifies Phase 0.3.2 `PluginStateController` lock-release+reconcile state-restore startup synchronization avoids transiently binding `Group 1`).
2. Save the `.logicx` project, close the project, and **quit Logic Pro 11 completely**.
3. Relaunch Logic Pro 11 and reopen the `.logicx` project.
4. Verify:
   - MASTER and TRACK load directly onto **Group 3** without creating/binding `g1.sock` transiently.
   - TRACK instances keep their saved `UID` (no unnecessary UID rotation on clean reopen).
   - MASTER binds cleanly without stale `GroupConflict`.
   - All TRACK instances reconnect automatically.

### Test 6: Multiple Open Logic Projects
1. Keep Project A open with MASTER on `Group 1`.
2. Open Project B simultaneously and insert MASTER on Stereo Out:
   - By default (`Group 1`), Project B's MASTER must report `GROUP CONFLICT` rather than stealing/corrupting Project A's socket.
   - Switch Project B's MASTER and Project B's TRACK instances to `Group 2` -> verify Project A (`Group 1`) and Project B (`Group 2`) operate independently without cross-project contamination.

### Test 7: Bit-Transparent Null Test Inside Logic Pro 11
1. Bounce a test region (drum loop / impulse / sine sweep) **with** TRACK + MASTER active, and bounce the exact same region **without** plugins (bypassed/removed).
2. Load both bounced files on two tracks in Logic Pro, flip polarity (Gain plugin -> Phase Invert L & R) on one track, and verify the summed output meter stays at `-inf` (digital silence).

### Test 8: Phase 0.4.1 Step 2 — Integrated Loudness (LUFS-I) Verification in Logic Pro 11
1. **Calibration Check (Sine / Pink Noise):** Feed a stereo `-18.0 dBFS` 1 kHz sine tone through TRACK -> Stereo Out MASTER during playback. Wait `>= 1 s` and verify both TRACK and MASTER settle within `0.1 LU` of Logic's Level/Loudness Meter Integrated readout.
2. **Play / Stop / Resume History:** Stop playback while playing music; verify Integrated Loudness remains stable on screen rather than drifting down with silence. Resume playback and verify accumulation continues cleanly.
3. **Loop & Timeline Seek:** Enable Cycle mode over a loud chorus vs quiet verse, let Cycle loop wrap several times, and verify LUFS-I updates cleanly without click-induced spikes.
4. **Bypass Handling:** Bypass TRACK or MASTER -> verify bypassed audio is excluded from LUFS-I integration while remaining bit-transparent. Un-bypass and verify measurement resumes cleanly.
5. **Reset Control:** Click **Reset** in TRACK and MASTER editors -> verify display returns to `-- LUFS` / `MEASURING...` immediately (and only resets the clicked plugin instance).
6. **MASTER Independence:** Insert MASTER on Stereo Out **without any TRACK plugin in the session** (and during `GROUP CONFLICT`) -> verify MASTER still measures Stereo Out LUFS-I accurately from its own audio bus.
7. **Track Duplication:** Duplicate a track (`Cmd+D`) with TRACK inserted -> verify both tracks display distinct persistent UIDs and measure independent LUFS-I values.
8. **State Persistence Scope:** Save and reopen the project -> verify session Group and UID restore cleanly, while Integrated Loudness begins fresh at `-- LUFS` (transient LUFS state is not serialized into `.logicx`).

### Test 9: Phase 0.4.1 Step 3 — True Peak (dBTP) Verification in Logic Pro 11
1. **Digital Silence (`NO SIGNAL`):** Before playback or when feeding digital zero during playback, verify `MAX TRUE PEAK (dBTP)` displays `-- dBTP` (with `NO SIGNAL` once zero frames arrive, or `MEASURING...` prior to audio).
2. **Inter-Sample Peak Catch:** Play a `-3.0 dBFS` 12 kHz (`Fs/4`) 45°-shifted sine or clipped brickwall limiter output through TRACK -> MASTER. Verify `MAX TRUE PEAK (dBTP)` captures inter-sample peaks `~ +0.1 dBTP` above the `-3.0 dBFS` sample peak and matches Logic's True Peak meter within `<= 0.1 dBTP`.
3. **Bypass, Pause & Seek Stability:** Stop playback -> `MAX TRUE PEAK` holds the session maximum until reset. Seek or Cycle-loop over loud/quiet sections and toggle AU bypass -> verify bypassed audio does not update True Peak and filter delay lines reset cleanly across discontinuities without losing the valid session maximum or creating phantom spikes.
4. **Independent Reset Controls:** Click **Reset** on the `MAX TRUE PEAK` card -> verify True Peak resets to `-- dBTP` (`MEASURING...`) while `INTEGRATED LOUDNESS (LUFS-I)` remains intact; click **Reset** on `INTEGRATED LOUDNESS` -> verify True Peak remains intact.
5. **MASTER Independence & Track Isolation:** Remove or mute all TRACK instances or trigger `GROUP CONFLICT` on a second MASTER -> verify MASTER computes Stereo Out True Peak strictly from its own audio bus (`0` IPC coupling). Duplicate tracks (`Cmd+D`) and verify independent TRACK True Peak readouts.
6. **64-bit Summing Toggle:** Toggle Logic's 64-bit precision processing setting (if active) -> verify identical True Peak values within `0.1 dBTP` (`< 1e-5 dBTP` mathematically) with zero audio glitches.
