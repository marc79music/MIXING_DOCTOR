# MIXING DOCTOR — Logic Pro 11 Testing Guide (Phase 0 Step 0.3.3)

> **Important:** Although Phase 0 Step 0.3.2 compiled and loaded in Logic Pro 11 previously, Phase 0 Step 0.3.3 has **NOT** yet been compiled or validated on Apple Silicon macOS with Logic Pro 11. Until these tests are executed on the updated build, Step 0.3.3 Logic compatibility remains **PENDING MACOS VALIDATION**.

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
