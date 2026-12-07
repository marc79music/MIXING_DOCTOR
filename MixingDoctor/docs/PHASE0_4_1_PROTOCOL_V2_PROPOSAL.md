# MIXING DOCTOR — PROTOCOL V2 PROPOSAL (SPECIFICATION CONSISTENCY ONLY)

- **Document ID:** `MD-PHASE-0.4.1-PROTOV2-REV3`
- **Phase 0.4.1 Scope Status:** **OUT OF SCOPE for Phase 0.4.1 (`OD-4` Option A).** Protocol V1 (`kProtocolVersion = 1`, `TrackFeaturePayloadV1` = 112 bytes) remains strictly untouched in Phase 0.4.1. This document defines the Phase 0.4.2 wire layout consistently with Phase 0.4.1 metrics.

---

## 1. Versioning & Coexistence Strategy (`OD-4`)

- Keep `kProtocolVersion = 1u` and all existing V1 structures (`16 B` `PacketHeader`, `120 B` `Register`, `104 B` `MetadataUpdate`, `112 B` `FeatureFrame`, `48 B` `MasterControlAck`, `32 B` `Heartbeat`).
- In Phase 0.4.2, introduce `kProtocolVersionV2 = 2u` and `TrackFeaturePayloadV2` (`alignas(8)`, `std::is_trivially_copyable_v`, `<= kMaxPacketPayloadBytes` = `4096 B`) so `SessionRegistry::handlePacket` dispatches safely on `packet.header.protocolVersion`.

---

## 2. Corrected `TrackFeaturePayloadV2` Layout (`336 Bytes`, Exact Offset Arithmetic)

All metric names match `PHASE0_4_1_DSP_SPECIFICATION_REV3.md` verbatim (`[1. Mathematically established]`):

| Offset | Size (B) | Type | Field |
|---|---|---|---|
| `0` | `16` | `uint8_t[16]` | `runtimeInstanceId` |
| `16` | `16` | `uint8_t[16]` | `persistentTrackUid` |
| `32` | `8` | `uint64_t` | `steadyTimestampNs` |
| `40` | `8` | `double` | `dawTimeSec` |
| `48` | `8` | `uint64_t` | `droppedAudioSamples` |
| `56` | `8` | `uint64_t` | `nonFiniteSampleCount` |
| `64` | `4` | `uint32_t` | `sampleRate` |
| `68` | `4` | `uint32_t` | `featureValidityMask` |
| `72` | `2` | `uint16_t` | `numChannels` |
| `74` | `2` | `uint16_t` | `flags` (`FeatureFlags`) |
| `76` | `1` | `uint8_t` | `spectralState` (`0..3`) |
| `77` | `1` | `uint8_t` | `oversamplingFactor` (`4`) |
| `78` | `2` | `uint16_t` | `transientCountDelta` |
| `80` | `8` | `float[2]` | `rmsDb` |
| `88` | `8` | `float[2]` | `peakDb` |
| `96` | `8` | `float[2]` | `truePeakDb` |
| `104` | `8` | `float[2]` | `crestSampleDb` |
| `112` | `8` | `float[2]` | `crestTruePeakDb` |
| `120` | `4` | `float` | `lufsMomentary` |
| `124` | `4` | `float` | `lufsShortTerm` |
| `128` | `4` | `float` | `lufsIntegrated` |
| `132` | `4` | `float` | `loudnessRangeLu` |
| `136` | `4` | `float` | `transientDensityHz` |
| `140` | `4` | `float` | `transientStrength` |
| `144` | `4` | `float` | `stereoCorrelation` |
| `148` | `4` | `float` | `sideEnergyRatio` |
| `152` | `4` | `float` | `midSideBalanceDb` |
| `156` | `4` | `float` | `lrBalance` |
| `160` | `4` | `float` | `spectralCentroidHz` |
| `164` | `4` | `float` | `spectralRolloffHz` |
| `168` | `4` | `float` | `spectralFlatness` |
| `172` | `4` | `float` | `spectralSlopeDbPerOct` |
| `176` | `32` | `float[8]` | `bandEnergyDb` |
| `208` | `120` | `float[30]` | `oneThirdBandDb` (`0..8` from S3 LF IIR, `9..29` from STFT) |
| `328` | `8` | `float[2]` | `momentaryRmsDb` |

- **Total Payload Size:** `328 + 8 =` **`336 bytes`** (`336 % 8 == 0`, zero implicit padding).
- **Total UDS Wire Packet Size (`PacketHeader` 16 B + Payload 336 B):** **`352 bytes`**.

### Recalculated 64-Track @ 15 Hz UDS Bandwidth (`[1. Mathematically established]`)
- **Payload only:** $64 \times 15 \times 336\text{ B} = \mathbf{322,560\text{ B/s}}$ (`315.0 KiB/s` $\approx 0.323\text{ MB/s}$).
- **Full wire frames ($352\text{ B}$):** $64 \times 15 \times 352\text{ B} = \mathbf{337,920\text{ B/s}}$ (`330.0 KiB/s` $\approx 0.338\text{ MB/s} \approx 2.70\text{ Mbps}$).

---

## 3. `FeatureValidityFlags` (`uint32_t`) & Registry Validation

- `kValidRmsPeak = 1u << 0`
- `kValidTruePeak = 1u << 1`
- `kValidCrest = 1u << 2`
- `kValidLufsMomentary = 1u << 3`
- `kValidLufsShortTerm = 1u << 4`
- `kValidLufsIntegrated = 1u << 5`
- `kValidLra = 1u << 6`
- `kValidTransients = 1u << 7`
- `kValidStereoBasic = 1u << 8` (`sideEnergyRatio`, `midSideBalanceDb`, `lrBalance`; `0` on Mono or silence)
- `kValidStereoCorrelation = 1u << 9` (also requires $E_L > \epsilon \land E_R > \epsilon$, `0` on hard-pan or Mono)
- `kValidSpectrum = 1u << 10`
- `kValidLowFreqBands = 1u << 11` (S3 `25..160 Hz` filter bank active/settled)
- `kSpectrumFresh = 1u << 12`
- `kAudioDiscontinuity = 1u << 13`

In Phase 0.4.2, `SessionRegistry` will validate `std::isfinite` on every float, explicit bounds per field (`[-200, +120]` dB, `[-120, +40]` LUFS, `[0, +120]` LRA, `[-1, +1]` correlation/balance, `[0, 1]` sideEnergyRatio/flatness, `spectralState <= 3`, `oversamplingFactor == 4`, `~kAllValidMask == 0`) prior to mutating `TrackEntry`.
