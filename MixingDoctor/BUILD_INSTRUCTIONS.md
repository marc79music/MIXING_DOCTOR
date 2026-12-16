# MIXING DOCTOR — Build Instructions (Phase 0.4.1 Step 3: True Peak + LUFS-I)

## 1. Prerequisites (macOS Apple Silicon)
- macOS 13.0 or later on Apple Silicon (`arm64`)
- Xcode Command Line Tools (or full Xcode) with AppleClang supporting C++20
- CMake `>= 3.22` (`brew install cmake`)
- Git + internet access to fetch JUCE `9.0.6` (or a local JUCE `9.0.6` directory passed via `MD_JUCE_PATH`)

## 2. Build AUv2 Plugins + Tests on macOS
```bash
cd MixingDoctor
chmod +x scripts/*.sh
./scripts/build_step0_3.sh
```
This configures CMake with:
- `-DCMAKE_BUILD_TYPE=Release`
- `-DCMAKE_OSX_ARCHITECTURES=arm64`
- `-DMD_ENABLE_JUCE=ON`
- `-DMD_BUILD_PLUGINS=ON`
- `-DMD_BUILD_TESTS=ON`

### Using a Pre-Cloned Local JUCE 9.0.6 Checkout (Offline Builds)
```bash
MD_JUCE_PATH=/path/to/JUCE-9.0.6 ./scripts/build_step0_3.sh
```

### Universal Binary (`arm64;x86_64`) Override
```bash
MD_OSX_ARCHITECTURES="arm64;x86_64" ./scripts/build_step0_3.sh
```

## 3. Install & Validate (`auval`)
```bash
./scripts/install_step0_3.sh
```
The transactional installer:
- Pre-validates both `.component` bundles and signs/verifies them in staging before mutating `~/Library/Audio/Plug-Ins/Components/`.
- Creates SHA-256 + byte-size + symlink manifests for existing installed bundles under `~/Library/Audio/Plug-Ins/MixingDoctor-Backups/<timestamp>-<pid>/` and verifies backups before touching `Components/`.
- Automatically rolls back and SHA-256 verifies restorations on any failure or `SIGINT`/`SIGTERM`, preserving backup directories for manual recovery.
- Runs `auval -v aufx Mdtr MxDr` and `auval -v aufx Mdms MxDr` if `auval` is present (`exit 0`). If `auval` is missing on the host, keeps the signed bundles and backups, emits `INSTALLED — AU VALIDATION NOT PERFORMED`, and exits with code `2`.

## 4. Uninstall
```bash
./scripts/uninstall_step0_3.sh
```

## 5. Core-Only Build, True Peak + LUFS-I Tests & Installer Tests (Linux / Non-AU Hosts)
When building on Linux (`cmake` present or direct `g++`/`clang++`), AUv2 bundles are skipped automatically while `MixingDoctorDsp`, `MixingDoctorCore`, all 14 Phase 0.3.3 unit/integration tests, `test_integrated_loudness`, `test_step2_lufs_integration`, `test_true_peak`, and `test_step3_true_peak_integration` compile and run:
```bash
./scripts/build_step0_3.sh
```
Or via direct `g++` (example `-O2`; repeat with `-O3`, `-O1 -g -fsanitize=address,undefined`, and `-O1 -g -fsanitize=thread`):
```bash
mkdir -p build_manual
SRCS="plugins/common/dsp/IntegratedLoudness.cpp plugins/common/dsp/TruePeak.cpp core/src/Uuid.cpp core/src/BasicAnalyzer.cpp core/src/UdsTransport.cpp core/src/SessionRegistry.cpp core/src/TrackRuntime.cpp core/src/MasterRuntime.cpp"
FLAGS="-std=c++20 -O2 -Wall -Wextra -Wpedantic -Wconversion -Werror -Icore/include -Iplugins/common -Itests -pthread"
for t in test_protocol_layout test_uuid test_spsc_ring_buffer test_basic_analyzer test_session_registry test_uds_transport test_audio_integrity test_plugin_runtime test_runtime_lifecycle test_registration_race test_plugin_state_lifecycle test_playhead_snapshot test_uds_lifecycle test_step2_lufs_integration test_step3_true_peak_integration sim_track_client bench_step3_true_peak; do
  g++ $FLAGS $SRCS tests/${t}.cpp -o build_manual/${t}
done
g++ $FLAGS -DMD_SIM_CLIENT_PATH=\"$(pwd)/build_manual/sim_track_client\" $SRCS tests/test_ipc_multiprocess.cpp -o build_manual/test_ipc_multiprocess
g++ $FLAGS plugins/common/dsp/IntegratedLoudness.cpp tests/test_integrated_loudness.cpp -o build_manual/test_integrated_loudness
g++ $FLAGS plugins/common/dsp/TruePeak.cpp tests/test_true_peak.cpp -o build_manual/test_true_peak
for t in test_protocol_layout test_uuid test_spsc_ring_buffer test_basic_analyzer test_session_registry test_uds_transport test_audio_integrity test_plugin_runtime test_runtime_lifecycle test_registration_race test_plugin_state_lifecycle test_playhead_snapshot test_uds_lifecycle test_ipc_multiprocess test_integrated_loudness test_step2_lufs_integration test_true_peak test_step3_true_peak_integration; do
  ./build_manual/${t}
done
./build_manual/bench_step3_true_peak
```

Run the mocked transactional installer validation suite (13 cases covering rollback, signals, SHA-256 backup/restore integrity, and missing `auval` exit code `2`):
```bash
bash tests/test_install_step0_3.sh
```
