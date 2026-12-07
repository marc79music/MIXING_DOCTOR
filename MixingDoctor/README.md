# MIXING DOCTOR — Phase 0 Step 0.3.2 (Stabilization Release)

**MIXING DOCTOR** is a zero-latency, bit-transparent AI-assisted mixing analysis architecture for **Logic Pro 11** on **Apple Silicon Macs** (C++20 / CMake / JUCE `9.0.6` / AUv2).

> **Phase 0 Step 0.3.2 Scope Notice:**
> Corrective stabilization building on Phase 0 Step 0.3.1 (`MIXING DOCTOR TRACK` and `MIXING DOCTOR MASTER`), eliminating registration state-machine races, preventing transport callback/lock-inversion deadlocks (`wakePipe_` + unlocked `onStateChange_`), enforcing strict Group `1..4` and `SessionRegistry` pre-mutation validation, hardening JUCE state synchronization via `PluginStateController` (lock-release+reconcile + generation-tagged async sync), and standardizing accurate lock-free real-time terminology.
> Phase 0.4 and Phase 1 features (project pairing, LUFS, True Peak, AI diagnostics) are intentionally excluded.

## Key Engineering Guarantees
- **Bit-transparent pass-through:** `processBlock` and `processBlockBypassed` (both 32-bit `float` and 64-bit `double`) never mutate audio samples (`0` added latency, `0.0` tail), preserving `-0.0` and denormals on output while sanitizing non-finite inputs only on the analysis tap.
- **Real-time safety:** The audio thread uses a lock-free atomic `audioGate_` and lock-free planar SPSC ring buffer (`SpscAudioRingBuffer`) — zero sockets, zero heap allocations, zero blocking locks, zero disk/network/AI calls.
- **Resilient & owned IPC:** `TRACK` connects to `MASTER` via `AF_UNIX` (`UdsTransport`) on a background worker thread, enforces strict per-connection ownership (`connectionId`) in `SessionRegistry`, serializes `Register` -> `MetadataUpdate` -> telemetry ordering by monotonic generation, and continues transparent audio pass-through when `MASTER` is absent or disconnected.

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
- `docs/PHASE0_STEP0_3_2.md` — Detailed Phase 0.3.2 defects fixed, lock hierarchy, test results, and macOS validation checklist.
- `docs/PHASE0_STEP0_3_1.md` — Phase 0.3.1 baseline stabilization notes.
- `BUILD_INSTRUCTIONS.md` — Prerequisites, CMake flags, offline JUCE checkout, core/sanitizer builds, and installer test suite.
- `LOGIC_PRO_TESTING_GUIDE.md` — Step-by-step Logic Pro 11 XPC/sandbox, instantiation, state restore, save/reopen, and null-test verification.
- `TROUBLESHOOTING.md` — `auval`, installer exit codes & backups, `AUComponentRegistrar`, `AF_UNIX` permissions, and `GroupConflict` diagnostics.
- `THIRD_PARTY_LICENSES.md` — JUCE 9.0.6 and system framework license details.
