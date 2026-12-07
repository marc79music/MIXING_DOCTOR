/**
 * @license
 * SPDX-License-Identifier: Apache-2.0
 */

import { Download, FileText, CheckCircle2, AlertTriangle, FileCode2, Terminal } from 'lucide-react';

const ARCHIVE_FILES = [
  'MixingDoctor/CMakeLists.txt',
  'MixingDoctor/cmake/FetchJuce.cmake',
  'MixingDoctor/core/include/md/Protocol.hpp',
  'MixingDoctor/core/include/md/RuntimeLifecycle.hpp',
  'MixingDoctor/core/include/md/PluginStateController.hpp',
  'MixingDoctor/core/include/md/Uuid.hpp',
  'MixingDoctor/core/src/Uuid.cpp',
  'MixingDoctor/core/include/md/SpscAudioRingBuffer.hpp',
  'MixingDoctor/core/include/md/BasicAnalyzer.hpp',
  'MixingDoctor/core/src/BasicAnalyzer.cpp',
  'MixingDoctor/core/include/md/ITelemetryTransport.hpp',
  'MixingDoctor/core/include/md/UdsTransport.hpp',
  'MixingDoctor/core/src/UdsTransport.cpp',
  'MixingDoctor/core/include/md/SessionRegistry.hpp',
  'MixingDoctor/core/src/SessionRegistry.cpp',
  'MixingDoctor/core/include/md/TrackRuntime.hpp',
  'MixingDoctor/core/src/TrackRuntime.cpp',
  'MixingDoctor/core/include/md/MasterRuntime.hpp',
  'MixingDoctor/core/src/MasterRuntime.cpp',
  'MixingDoctor/plugins/CMakeLists.txt',
  'MixingDoctor/plugins/common/MixingDoctorPluginUtils.hpp',
  'MixingDoctor/plugins/common/MixingDoctorUi.hpp',
  'MixingDoctor/plugins/track/TrackPluginProcessor.hpp',
  'MixingDoctor/plugins/track/TrackPluginProcessor.cpp',
  'MixingDoctor/plugins/track/TrackPluginEditor.hpp',
  'MixingDoctor/plugins/track/TrackPluginEditor.cpp',
  'MixingDoctor/plugins/master/MasterPluginProcessor.hpp',
  'MixingDoctor/plugins/master/MasterPluginProcessor.cpp',
  'MixingDoctor/plugins/master/MasterPluginEditor.hpp',
  'MixingDoctor/plugins/master/MasterPluginEditor.cpp',
  'MixingDoctor/resources/au_components_manifest.json',
  'MixingDoctor/THIRD_PARTY_LICENSES.md',
  'MixingDoctor/tests/CMakeLists.txt',
  'MixingDoctor/tests/TestHarness.hpp',
  'MixingDoctor/tests/test_protocol_layout.cpp',
  'MixingDoctor/tests/test_uuid.cpp',
  'MixingDoctor/tests/test_spsc_ring_buffer.cpp',
  'MixingDoctor/tests/test_basic_analyzer.cpp',
  'MixingDoctor/tests/test_session_registry.cpp',
  'MixingDoctor/tests/test_uds_transport.cpp',
  'MixingDoctor/tests/test_audio_integrity.cpp',
  'MixingDoctor/tests/test_plugin_runtime.cpp',
  'MixingDoctor/tests/test_runtime_lifecycle.cpp',
  'MixingDoctor/tests/test_registration_race.cpp',
  'MixingDoctor/tests/test_plugin_state_lifecycle.cpp',
  'MixingDoctor/tests/test_playhead_snapshot.cpp',
  'MixingDoctor/tests/test_uds_lifecycle.cpp',
  'MixingDoctor/tests/sim_track_client.cpp',
  'MixingDoctor/tests/test_ipc_multiprocess.cpp',
  'MixingDoctor/tests/test_install_step0_3.sh',
  'MixingDoctor/scripts/build_step0_1.sh',
  'MixingDoctor/scripts/build_step0_2.sh',
  'MixingDoctor/scripts/build_step0_3.sh',
  'MixingDoctor/scripts/install_step0_3.sh',
  'MixingDoctor/scripts/uninstall_step0_3.sh',
  'MixingDoctor/scripts/package_zip.sh',
  'MixingDoctor/README.md',
  'MixingDoctor/BUILD_INSTRUCTIONS.md',
  'MixingDoctor/LOGIC_PRO_TESTING_GUIDE.md',
  'MixingDoctor/TROUBLESHOOTING.md',
  'MixingDoctor/docs/PHASE0_STEP0_2.md',
  'MixingDoctor/docs/PHASE0_STEP0_3_1.md',
  'MixingDoctor/docs/PHASE0_STEP0_3_2.md',
  'MixingDoctor/docs/PHASE0_STEP0_3_3.md',
];

const VERIFIED_CHECKS = [
  'GCC 12.2.0 (-std=c++20 -Wall -Wextra -Wpedantic -Wconversion -Werror): 14/14 PASS under -O2, -O3, and UBSan',
  'ThreadSanitizer (-fsanitize=thread): 13/13 unit, playhead-seqlock, UDS-lifecycle, registration-race, state-lifecycle, registry & audio suites PASS (0 races)',
  'test_playhead_snapshot & test_uds_lifecycle: concurrent UINT64_MAX wraparound + 400k stress (0 allocs) & L1-L12 shutdown/self-stop guards PASS',
  'test_audio_integrity: 600 TrackRuntime + 600 MasterRuntime pass-through combinations (0 allocs) PASS',
  'tests/test_install_step0_3.sh: 13/13 mocked transactional installer & SHA-256 backup/rollback tests PASS',
];

const UNTESTED_ITEMS = [
  'AppleClang / macOS arm64 compilation of JUCE 9.0.6 AUv2 .component bundles for Step 0.3.3 (requires macOS + Xcode + CMake).',
  'auval -v aufx Mdtr MxDr and auval -v aufx Mdms MxDr validation for Step 0.3.3 (requires macOS).',
  'Logic Pro 11 hosting verification for Step 0.3.3 (historical note: Step 0.3.2 compiled and loaded in Logic Pro 11).',
];

export default function App() {
  return (
    <div className="min-h-screen bg-zinc-950 text-zinc-100 px-6 py-12 font-sans antialiased">
      <div className="max-w-3xl mx-auto space-y-8">
        <header className="border-b border-zinc-800 pb-6 flex flex-col gap-4">
          <div>
            <p className="text-xs uppercase tracking-widest text-zinc-400">
              Phase 0 · Step 0.3.3 Concurrency &amp; UDS Shutdown Deliverables
            </p>
            <h1 className="text-2xl font-semibold tracking-tight text-white mt-1">
              MIXING DOCTOR — AUv2 TRACK &amp; MASTER Plugins
            </h1>
            <p className="text-sm text-zinc-400 mt-1">
              C++20 · JUCE 9.0.6 · AUv2 (MxDr / Mdtr &amp; Mdms) · Bit-Transparent Zero-Latency Pass-Through
            </p>
          </div>
          <div className="flex flex-wrap gap-3">
            <a
              href="/MixingDoctor-Phase0-Step0.3.3-FINAL.zip"
              download="MixingDoctor-Phase0-Step0.3.3-FINAL.zip"
              className="inline-flex items-center justify-center gap-2 rounded-lg bg-emerald-500 hover:bg-emerald-400 text-zinc-950 font-medium text-sm px-4 py-2.5 transition-colors"
            >
              <Download className="w-4 h-4" />
              Download Source ZIP (Step 0.3.3)
            </a>
            <a
              href="/MixingDoctor-Phase0-Step0.3.3-FINAL-REPORT.txt"
              download="MixingDoctor-Phase0-Step0.3.3-FINAL-REPORT.txt"
              className="inline-flex items-center justify-center gap-2 rounded-lg border border-zinc-700 bg-zinc-900 hover:bg-zinc-800 text-zinc-100 font-medium text-sm px-4 py-2.5 transition-colors"
            >
              <FileText className="w-4 h-4" />
              Download Step 0.3.3 Report (.txt)
            </a>
            <a
              href="/MixingDoctor-Phase0-Step0.4.1-SPEC-AUDIT-REPORT.txt"
              download="MixingDoctor-Phase0-Step0.4.1-SPEC-AUDIT-REPORT.txt"
              className="inline-flex items-center justify-center gap-2 rounded-lg border border-sky-700/70 bg-sky-950/60 hover:bg-sky-900/60 text-sky-100 font-medium text-sm px-4 py-2.5 transition-colors"
            >
              <FileText className="w-4 h-4" />
              Download Phase 0.4.1 Audit &amp; Spec (.txt)
            </a>
            <a
              href="/MixingDoctor-Phase0-Step0.4.1-REV3-REPORT.txt"
              download="MixingDoctor-Phase0-Step0.4.1-REV3-REPORT.txt"
              className="inline-flex items-center justify-center gap-2 rounded-lg border border-indigo-700/70 bg-indigo-950/60 hover:bg-indigo-900/60 text-indigo-100 font-medium text-sm px-4 py-2.5 transition-colors"
            >
              <FileText className="w-4 h-4" />
              Download Phase 0.4.1 Rev 3 Summary (.txt)
            </a>
            <a
              href="/MixingDoctor-Phase0-Step0.4.1-REV3.1-FINAL-AUDIT-REPORT.txt"
              download="MixingDoctor-Phase0-Step0.4.1-REV3.1-FINAL-AUDIT-REPORT.txt"
              className="inline-flex items-center justify-center gap-2 rounded-lg border border-violet-600/80 bg-violet-950/70 hover:bg-violet-900/70 text-violet-100 font-medium text-sm px-4 py-2.5 transition-colors"
            >
              <FileText className="w-4 h-4" />
              Download Phase 0.4.1 Rev 3.1 Audit (.txt)
            </a>
          </div>
        </header>

        <section className="rounded-xl border border-zinc-800 bg-zinc-900/60 p-5 space-y-3">
          <div className="flex items-center gap-2 text-sm font-medium text-emerald-400">
            <CheckCircle2 className="w-4 h-4" />
            <span>Core, Race, Lifecycle &amp; Installer Verified Locally (GCC 12.2.0, Linux x86_64)</span>
          </div>
          <ul className="space-y-1.5 text-sm text-zinc-300 font-mono">
            {VERIFIED_CHECKS.map((item) => (
              <li key={item} className="leading-relaxed">
                • {item}
              </li>
            ))}
          </ul>
        </section>

        <section className="rounded-xl border border-amber-900/50 bg-amber-950/20 p-5 space-y-3">
          <div className="flex items-center gap-2 text-sm font-medium text-amber-400">
            <AlertTriangle className="w-4 h-4" />
            <span>Not Tested in This Container (Requires Apple Silicon Mac)</span>
          </div>
          <ul className="space-y-1.5 text-sm text-zinc-300">
            {UNTESTED_ITEMS.map((item) => (
              <li key={item} className="leading-relaxed">
                • {item}
              </li>
            ))}
          </ul>
        </section>

        <section className="rounded-xl border border-zinc-800 bg-zinc-900/60 p-5 space-y-3">
          <div className="flex items-center gap-2 text-sm font-medium text-zinc-200">
            <Terminal className="w-4 h-4 text-zinc-400" />
            <span>Build, Install &amp; Validate on Apple Silicon Mac</span>
          </div>
          <pre className="text-xs font-mono bg-zinc-950 border border-zinc-800 rounded-lg p-4 overflow-x-auto text-zinc-300">
{`unzip MixingDoctor-Phase0-Step0.3.3-FINAL.zip
cd MixingDoctor
chmod +x scripts/*.sh
./scripts/build_step0_3.sh
./scripts/install_step0_3.sh`}
          </pre>
        </section>

        <section className="rounded-xl border border-zinc-800 bg-zinc-900/60 p-5 space-y-3">
          <div className="flex items-center gap-2 text-sm font-medium text-zinc-200">
            <FileCode2 className="w-4 h-4 text-zinc-400" />
            <span>Included Files ({ARCHIVE_FILES.length})</span>
          </div>
          <div className="grid grid-cols-1 sm:grid-cols-2 gap-1.5 text-xs font-mono text-zinc-400">
            {ARCHIVE_FILES.map((file) => (
              <div key={file} className="truncate">
                {file}
              </div>
            ))}
          </div>
        </section>
      </div>
    </div>
  );
}
