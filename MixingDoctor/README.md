# MIXING DOCTOR — Phase 0 Step 0.3.3 (Concurrency & UDS Shutdown Hardening)

**MIXING DOCTOR** is a zero-latency, bit-transparent AI-assisted mixing analysis architecture for **Logic Pro 11** on **Apple Silicon Macs** (C++20 / CMake / JUCE `9.0.6` / AUv2).

> **Phase 0 Step 0.3.3 Scope Notice:**
> Targeted concurrency and shutdown hardening building on Phase 0 Step 0.3.2 (`MIXING DOCTOR TRACK` and `MIXING DOCTOR MASTER`), strengthening lock-free playhead snapshot memory ordering (`std::memory_order_seq_cst` atomic seqlock for C++20/ARM64/TSan soundness) and enforcing strict external-owner thread joining across `UdsServer`, `UdsClient`, `TrackRuntime`, and `MasterRuntime` (removing `worker_.detach()`, adding interruptible `poll()` wakeup pipes, and safe `requestStop()` / self-stop guards).
> Phase 0.4 and Phase 1 features (project pairing, LUFS, True Peak, AI diagnostics) are intentionally excluded.

## Key Engineering Guarantees
- **Bit-transparent pass-through:** `processBlock` and `processBlockBypassed` (both 32-bit `float` and 64-bit `double`) never mutate audio samples (`0` added latency, `0.0` tail), preserving `-0.0` and denormals on output while sanitizing non-finite inputs only on the analysis tap.
- **Real-time safety:** The audio thread uses a lock-free atomic `audioGate_` and lock-free planar SPSC ring buffer (`SpscAudioRingBuffer` with `seq_cst` lock-free atomic playhead seqlock) — zero sockets, zero heap allocations, zero blocking locks, zero disk/network/AI calls.
- **Resilient & owned IPC:** `TRACK` connects to `MASTER` via `AF_UNIX` (`UdsTransport`) on an explicitly owned, always-joined background worker thread (zero `detach()`), enforces strict per-connection ownership (`connectionId`) in `SessionRegistry`, serializes `Register` -> `MetadataUpdate` -> telemetry ordering by monotonic generation, and continues transparent audio pass-through when `MASTER` is absent or disconnected.

## AUv2 Identifiers
| Plugin | Name | Type | Subtype | Manufacturer | Bundle ID |
|---|---|---|---|---|---|
| Track | `MIXING DOCTOR TRACK` | `aufx` | `Mdtr` | `MxDr` | `com.mixingdoctor.track` |
| Master | `MIXING DOCTOR MASTER` | `aufx` | `Mdms` | `MxDr` | `com.mixingdoctor.master` |

## Quick Start (Apple Silicon macOS)
```bash
cd MixingDoctor
chmod +x scripts/*.sh
./scripts/build_step0_3.sh
./scripts/install_step0_3.sh
```

See:
- `docs/PHASE0_STEP0_3_3.md` — Phase 0.3.3 playhead memory-ordering proof, UDS thread-ownership & shutdown hardening, test results, and macOS validation checklist.
- `docs/PHASE0_STEP0_3_2.md` — Phase 0.3.2 registration-race, IPC, registry validation, and JUCE state synchronization notes.
- `docs/PHASE0_STEP0_3_1.md` — Phase 0.3.1 baseline stabilization notes.
- `BUILD_INSTRUCTIONS.md` — Prerequisites, CMake flags, offline JUCE checkout, core/sanitizer builds, and installer test suite.
- `LOGIC_PRO_TESTING_GUIDE.md` — Step-by-step Logic Pro 11 XPC/sandbox, instantiation, state restore, save/reopen, and null-test verification.
- `TROUBLESHOOTING.md` — `auval`, installer exit codes & backups, `AUComponentRegistrar`, `AF_UNIX` permissions, and `GroupConflict` diagnostics.
- `THIRD_PARTY_LICENSES.md` — JUCE 9.0.6 and system framework license details.
