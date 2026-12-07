# MIXING DOCTOR — Phase 0 Step 0.3.3 Engineering & Concurrency Hardening Notes

## 1. Scope & Baseline
- **Authoritative GitHub Baseline:** `https://github.com/marc79music/MIXING_DOCTOR` (`branch: main`, base commit `27306e18327de73da442f99e86f6d88abd26559e`, Phase 0 Step 0.3.2 FINAL).
- **Historical User Validation on Baseline:** Phase 0.3.2 was confirmed by the user to compile on Apple Silicon macOS and open/load/function inside Logic Pro 11. Phase 0.3.3 preserves that validated architecture cleanly while hardening the two remaining concurrency and shutdown areas identified during source audit.
- **Strict Scope Boundary:**
  - **In Scope:** ONLY Task A (Playhead snapshot concurrency & C++20 / ARM64 memory ordering) and Task B (Safe UDS client/server shutdown & worker thread ownership).
  - **Preserved Unchanged:** Audio pass-through (zero-latency, bit-transparent `float`/`double`), `Protocol.hpp` v1 wire format, AUv2 identifiers (`aufx/Mdtr/MxDr` `com.mixingdoctor.track`, `aufx/Mdms/MxDr` `com.mixingdoctor.master`), Session Groups `1..4`, JUCE `PluginStateController` / UI / editors, installer scripts, and CMake build structure.
  - **Excluded:** Zero Phase 0.4 or Phase 1 features (no pairing protocol v2, no LUFS, no True Peak, no AI diagnostics).

---

## 2. Task A — Playhead Snapshot Concurrency & C++20 / ARM64 Memory Ordering

### Root Causes in Phase 0.3.2 (`SpscAudioRingBuffer.hpp`)
1. Writer (`updatePlayheadLockFree`):
   - `playheadSeq_.store(s + 1u, std::memory_order_release)` followed by `std::memory_order_relaxed` payload stores did **not** prevent subsequent relaxed payload stores from being reordered before the odd sequence write under the C++20 memory model or on weakly ordered ARM64 cores.
2. Reader (`tryReadLatestPlayhead`):
   - `std::memory_order_relaxed` payload loads followed by `playheadSeq_.load(std::memory_order_acquire)` did **not** prevent earlier relaxed payload loads from being reordered after the second sequence check (`s2`), permitting mixed-generation reads without failing `s1 == s2`.
3. ThreadSanitizer Constraint with `-Werror`:
   - Standalone `std::atomic_thread_fence(...)` triggers GCC `-Werror=tsan` (`'atomic_thread_fence' is not supported with '-fsanitize=thread'`) and is ignored by ThreadSanitizer's happens-before analyzer.

### Solution Implemented (`MixingDoctor/core/include/md/SpscAudioRingBuffer.hpp`)
- Retained lock-free per-field atomic storage (`playheadSeq_`, `playheadDawTimeBits_`, `playheadBpmBits_`, `playheadSteadyNs_`, `playheadFlags_`) with compile-time `is_always_lock_free` `static_assert`s.
- Switched the seqlock sequence and payload accesses in both `updatePlayheadLockFree()` and `tryReadLatestPlayhead()` to pure per-object `std::memory_order_seq_cst` (zero standalone `std::atomic_thread_fence` calls):
  - **Formal C++20 Proof (`[atomics.order]/4`):** All sequence and payload operations participate in C++20's single total sequential-consistency order `S`, consistent with `sequenced-before` and modification order. For write cycle `m` (even sequence `2m`):
    `W_m.odd (2m-1) < W_m.payload[k] < W_m.even (2m)`.
    If reader `R` observes `R.s1 == 2m` and `R.s2 == 2m`, then in `S`:
    `W_m.payload[k] < W_m.even < R.s1 < R.payload[k] < R.s2 < W_{m+1}.odd < W_{m+1}.payload[k]`.
    By coherence-ordered-before in `S`, every `R.payload[k]` must read generation `m` — torn or mixed-generation snapshots are impossible.
  - **ARM64 Hardware Mapping:** Compiles directly to ARMv8 RCsc `LDAR`/`STLR` instructions with zero `DMB` fences and full Apple Silicon hardware ordering.
  - **TSan Cleanliness:** Every shared field is a lock-free `std::atomic`, compiling cleanly under `-Werror -fsanitize=thread` with zero data races.
- Added `friend struct PlayheadSeqlockTestAccess;` strictly for deterministic `UINT64_MAX` sequence wraparound testing in `test_playhead_snapshot.cpp`.

---

## 3. Task B — Safe UDS Shutdown & Thread Ownership Hardening

### Root Causes in Phase 0.3.2
1. `MasterRuntime::stopWorker()` and `TrackRuntime::stopWorker()` fell back to `worker_.detach()` when `worker_.get_id() == std::this_thread::get_id()`, risking use-after-free on `this` if `MasterRuntime` or `TrackRuntime` were destroyed while the worker thread had not yet exited.
2. `UdsServer::stop()` and `UdsClient::stop()` lacked an explicit external-owner lifecycle contract, `wakePipe_` in `UdsServer`, `poll()`-interruptible backoff wait in `UdsClient`, leaf `wakeMutex_` protection around pipe fd close/signaling, and safe self-stop degradation (`requestStop()`).
3. In `TrackRuntime::workerLoop()`, `workerStop_` was read inside `txControlMutex_` without atomic semantics or `workerLifecycleMutex_`.

### Explicit Thread Ownership Policy Implemented
- **Owner-Join Contract:** Only external owner threads may perform synchronous joining `stop()` / `start()` / `setSessionGroup()` or destroy `UdsServer`, `UdsClient`, `MasterRuntime`, and `TrackRuntime`.
- **No `detach()` Anywhere:** Zero `detach()` calls remain anywhere in `MixingDoctor/core` or `MixingDoctor/plugins`. Both `MasterRuntime::stopWorker()` and `TrackRuntime::stopWorker()` unconditionally join `worker_` from external threads and never detach.
- **Cooperative Non-Blocking Cancellation (`requestStop()`):**
  - Added `virtual void requestStop() noexcept {}` to `ITelemetryServerTransport` and `ITelemetryClientTransport`.
  - `UdsServer::requestStop()`, `UdsClient::requestStop()`, `MasterRuntime::requestStop()`, and `TrackRuntime::requestStop()` atomically set stop flags, wake condition variables, and signal `wakePipe_` without blocking or joining.
- **Immediate `poll()` Wakeup & Safe Pipe Locking (`UdsTransport.{hpp,cpp}`):**
  - Added `wakePipe_[2]` to `UdsServer` alongside `UdsClient` and replaced sleep-polling reconnect backoff in `UdsClient::runLoop()` with `::poll(&wakePfd, 1, waitMs)` on `wakePipe_[0]` so 5 s reconnect backoff exits in `< 5 ms` upon `requestStop()` / `stop()`.
  - Protected all `wakePipe_` open, signal, and close operations under leaf `wakeMutex_` so concurrent `sendPacket()` / `sendToConnection()` calls never write to a closing pipe descriptor.
  - Serialized callback registration/snapshot under `callbackMutex_` and always copied callbacks out before unlocking and invoking them.
  - `UdsClient::stop()` releases `lifecycleMutex_` prior to calling `onStateChange_(Disconnected)`.
- **Self-Stop / Same-Thread Guards:**
  - Calling `stop()` (or `start()` / `setSessionGroup()`) from inside a worker callback on `UdsServer`, `UdsClient`, `MasterRuntime`, or `TrackRuntime` increments `selfStopAttempts_`, safely degrades `stop()` to `requestStop()` (leaving the thread joinable and avoiding closing fds or clearing buffers underneath `runLoop()`), and never detaches or self-joins.
  - Calling `~UdsServer()`, `~UdsClient()`, `~MasterRuntime()`, or `~TrackRuntime()` from its own active worker thread triggers `std::abort()` (hard contract violation guard) rather than detaching or self-joining.
- **`TrackRuntime::workerStop_` Atomicity:** Converted `TrackRuntime::workerStop_` to `std::atomic<bool>` (still written under `workerLifecycleMutex_` before `workerCv_.notify_all()`) so reads inside `txControlMutex_` are TSan race-free.
- **Early-Return Non-Interference:** `TrackRuntime::stopLocked()` and `MasterRuntime::stopLocked()` preserve exact Phase 0.3.2 early-return when already `Stopped`, ensuring pre-`start()` transport setup (including mock barriers) is undisturbed.

### Preserved Non-RT Lock Hierarchy
- **`UdsServer`:** `lifecycleMutex_` (never held across `worker_.join()`) -> `clientsMutex_`; `callbackMutex_` (copied and unlocked before callbacks); `wakeMutex_` (pure leaf); `workerIdMutex_` (pure leaf); `txMutex_` per `ClientConnection` (pure leaf).
- **`UdsClient`:** `lifecycleMutex_` (never held across `worker_.join()` or `onStateChange_`) -> `txMutex_` (pure leaf); `callbackMutex_` (copied and unlocked before callbacks); `wakeMutex_` (pure leaf); `workerIdMutex_` (pure leaf).
- **`TrackRuntime`:** `lifecycleMutex_` -> `workerLifecycleMutex_` -> `dspMutex_` -> `metaMutex_`; `txControlMutex_` (never nested across blocking sends inside `metaMutex_`); `snapshotMutex_` (pure leaf).
- **`MasterRuntime`:** `lifecycleMutex_` -> `dspMutex_` -> `snapshotMutex_`; `workerCvMutex_` never nested with `lifecycleMutex_` or held across `worker_.join()`.

---

## 4. Modified & Added Files
- **Modified Core Headers/Sources:**
  - `MixingDoctor/core/include/md/SpscAudioRingBuffer.hpp`
  - `MixingDoctor/core/include/md/ITelemetryTransport.hpp`
  - `MixingDoctor/core/include/md/UdsTransport.hpp`, `MixingDoctor/core/src/UdsTransport.cpp`
  - `MixingDoctor/core/include/md/MasterRuntime.hpp`, `MixingDoctor/core/src/MasterRuntime.cpp`
  - `MixingDoctor/core/include/md/TrackRuntime.hpp`, `MixingDoctor/core/src/TrackRuntime.cpp`
- **Added / Updated Tests:**
  - `MixingDoctor/tests/test_playhead_snapshot.cpp` (init/reset, `-0.0`/`DBL_MAX`/`UINT64_MAX`, concurrent `UINT64_MAX` wraparound, 400k concurrent writer/reader stress test with zero-alloc guard)
  - `MixingDoctor/tests/test_uds_lifecycle.cpp` (L1–L12 deterministic UDS & runtime shutdown tests: rapid start/stop/restart, concurrent stops, 5s-backoff immediate wakeup, CV-barrier external destructor join, callback `requestStop()` & direct self-`stop()`/`start()`, `MasterRuntime`/`TrackRuntime` shutdown, multi-threaded stress)
  - `MixingDoctor/tests/CMakeLists.txt`
- **Updated Documentation & Packaging:**
  - `MixingDoctor/docs/PHASE0_STEP0_3_3.md`
  - `MixingDoctor/README.md`, `MixingDoctor/BUILD_INSTRUCTIONS.md`, `MixingDoctor/LOGIC_PRO_TESTING_GUIDE.md`, `MixingDoctor/TROUBLESHOOTING.md`
  - `MixingDoctor/scripts/package_zip.sh`

---

## 5. Exact Automated Verification Results (Linux x86_64)
Toolchain: `g++ (Debian 12.2.0-14+deb12u1) 12.2.0`, `bash 5.2.15`, `sha256sum` (`cmake`, AppleClang, macOS SDK, JUCE `9.0.6`, `auval`, and Logic Pro 11 are **not** installed in this Linux environment).

All C++20 builds compiled cleanly with zero warnings under `-std=c++20 -Wall -Wextra -Wpedantic -Wconversion -Werror`:
1. **`-O2`**: **14 / 14 PASS**
   - `test_protocol_layout`, `test_uuid`, `test_spsc_ring_buffer`, `test_basic_analyzer`, `test_session_registry`, `test_uds_transport`, `test_audio_integrity` (600 Track + 600 Master combinations, 0 allocs), `test_plugin_runtime`, `test_runtime_lifecycle`, `test_registration_race`, `test_plugin_state_lifecycle`, `test_playhead_snapshot`, `test_uds_lifecycle`, `test_ipc_multiprocess` (`tracks=64 unique_pids=64 wall_sec=1.75839 total_feature_frames=1274 avg_frames_per_track=19.9062 measured_rx_KB_per_sec=90.5658 master_cpu_sec=0.03 master_cpu_pct=1.70611 dropped_audio_samples=0`).
2. **`-O3`**: **14 / 14 PASS**
   - All 14 suites passed (`test_ipc_multiprocess`: `tracks=64 unique_pids=64 wall_sec=1.75574 total_feature_frames=1299 avg_frames_per_track=20.2969 measured_rx_KB_per_sec=92.4824 master_cpu_sec=0.11 master_cpu_pct=6.26517 dropped_audio_samples=0`).
3. **UBSan (`-O1 -g -fsanitize=undefined -fno-omit-frame-pointer`, `UBSAN_OPTIONS="print_stacktrace=1:halt_on_error=1"`)**: **14 / 14 PASS**
   - All 14 suites passed with zero UB findings (`test_ipc_multiprocess`: `tracks=64 unique_pids=64 wall_sec=1.85509 total_feature_frames=1362 avg_frames_per_track=21.2812 measured_rx_KB_per_sec=91.7745 master_cpu_sec=0.06 master_cpu_pct=3.23434 dropped_audio_samples=0`).
4. **TSan (`-O1 -g -fsanitize=thread -fno-omit-frame-pointer`, `TSAN_OPTIONS="halt_on_error=1 second_deadlock_stack=1"`)**:
   - **13 / 13 unit, DSP, concurrency, playhead-seqlock, UDS-lifecycle, registration-race, and plugin-state-lifecycle suites PASS** (`0` data races, `0` deadlocks, `0` lock inversions).
   - `test_ipc_multiprocess`: Failed under TSan (`exit=1`, `tracks=0` within the 6000 ms connection window due to spawning 64 TSan-instrumented child processes simultaneously in the container, `wall_sec=11.8649`); zero ThreadSanitizer data-race or deadlock reports emitted. (Passed under `-O2`, `-O3`, and UBSan.)
5. **Shell & Transactional Installer Verification**:
   - `bash -n MixingDoctor/scripts/*.sh MixingDoctor/tests/test_install_step0_3.sh`: **PASS**.
   - `bash MixingDoctor/tests/test_install_step0_3.sh`: **13 / 13 PASS** (mocked macOS commands).

---

## 6. Real-Time Audio Safety Non-Regression Audit
- `tapAudioFloat()` / `tapAudioDouble()` in `TrackRuntime` and `MasterRuntime` remain strictly lock-free atomic (`audioGate_` + lock-free `SpscAudioRingBuffer` with `seq_cst` atomic seqlock fields — verified `is_always_lock_free`).
- Zero mutex locks, zero heap allocations (`test_audio_integrity` & `test_playhead_snapshot` `AllocationGuard` = `0`), zero thread joins, zero `detach()`, zero socket/file I/O on the audio thread.

---

## 7. Required Manual Apple Silicon macOS Validation (Pending for Phase 0.3.3)
Historical note: Phase 0.3.2 compiled and loaded in Logic Pro 11 per user confirmation; Phase 0.3.3 has **NOT** yet been built or run on macOS/Apple Silicon:
1. Build AUv2 bundles natively against JUCE `9.0.6`: `./scripts/build_step0_3.sh`
2. Install & run Apple AU validation: `./scripts/install_step0_3.sh` (verify exit `0`), `auval -v aufx Mdtr MxDr`, `auval -v aufx Mdms MxDr`
3. Verify plugin instantiation, save/reopen, session shutdown/teardown (`AUHostingServiceXPC_arrow` unload), and bit-transparent null test in Logic Pro 11 (`LOGIC_PRO_TESTING_GUIDE.md`).
