# MIXING DOCTOR — PHASE 0.4.1 STEP 2 INTEGRATION PLAN (PROPOSAL)

- **Document ID:** `MD-PHASE-0.4.1-STEP2-PLAN`
- **Status:** Proposal for Step 2 — **Not yet integrated into `TrackRuntime`, `MasterRuntime`, or AU plugins**

---

## 1. Ownership & Threading Architecture

1. **Worker-Thread Ownership (Zero Audio-Thread Cost):**
   - `TrackRuntime` and `MasterRuntime` will each own one `md::dsp::IntegratedLoudness` instance alongside `BasicAnalyzer` (protected by existing `dspMutex_` under the established lock hierarchy `lifecycleMutex_ -> workerLifecycleMutex_ -> dspMutex_ -> snapshotMutex_`).
   - **Zero** `IntegratedLoudness` calls occur inside `tapAudioFloat()` / `tapAudioDouble()` or JUCE `processBlock()` / `processBlockBypassed()`.
   - Zero `std::chrono::steady_clock::now()`, zero mutexes, and zero allocations are added to the audio callback.
2. **Lifecycle Synchronization & Preallocation:**
   - Inside `TrackRuntime::prepare()` / `MasterRuntime::prepare()`: call `integratedLoudness_.prepare(sampleRate_, numChannels_)` under `dspMutex_` after `disableAudioGateAndWaitForProducers()`. Preallocates 5.13 MiB (exact buffer + 200,000-bin histogram) once during initialization; 0 B allocated subsequently.
   - Inside `TrackRuntime::release()` / `MasterRuntime::release()`: call `integratedLoudness_.reset()`.

---

## 2. Historical Eligibility, Bypass, Discontinuity & Dynamic Channel Handling

*(Requires Step 2 `BlockDescriptor` / Option A admission per REV 3.10 before full live wiring):*
1. **Eligibility Gate:** Feed `integratedLoudness_.processBlock(...)` on the worker thread ONLY for dequeued audio blocks where `isPlaying && !isBypassed && !bufferCorrupt`. When paused or bypassed, skip pushing to `integratedLoudness_` so programme loudness freezes cleanly.
2. **Discontinuity Boundary (`Strategy A`):** When a ring overflow, play/bypass transition, or DAW seek discontinuity occurs, invoke `integratedLoudness_.resetDiscontinuity()`. This zeros the K-weighting biquad delay lines and partial 400 ms window while preserving the committed programme-long Integrated Loudness history.
3. **Mono <-> Stereo Transitions:** Rely on `SpscAudioRingBuffer` zero-filling of missing channel 1 or re-preparing when host channel layout changes; `IntegratedLoudness::processBlock` enforces explicit channel count match (`channelCount == channelCount_`).

---

## 3. UI Exposure & Session Isolation (Preserving IPC Protocol V1)

1. **Protocol V1 Preservation (`Protocol.hpp`):**
   - Do **NOT** modify `TrackRegistrationPayloadV1` (`120 B`), `TrackMetadataUpdatePayloadV1` (`104 B`), `TrackFeaturePayloadV1` (`112 B`), `MasterControlAckPayloadV1` (`48 B`), or `HeartbeatPayloadV1` (`32 B`).
   - Local plugin UI telemetry (`TrackUiSnapshot` / `MasterUiSnapshot`) can expose local `integratedLufs` and `MeasurementStatus` (`InvalidConfiguration`, `NoMeasurementYet`, `SilenceOrBelowGate`, `Valid`, `NumericalError`) for local bus/track readout without altering the IPC wire layout.
   - Cross-track transmission of Phase 0.4.1 extended metrics (`LUFS-I`, `LRA`, `True Peak`, `S3`) will wait for the planned additive **IPC Protocol V2** step while preserving V1 backwards compatibility.
2. **Session Isolation:** Each `TrackRuntime` and `MasterRuntime` instance owns an isolated `IntegratedLoudness` object; `SessionRegistry` group isolation (`sessionGroupId` 1–4) remains untouched.
