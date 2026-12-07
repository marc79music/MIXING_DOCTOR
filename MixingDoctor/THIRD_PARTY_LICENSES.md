# Third-Party Licenses

## 1. JUCE Framework (v9.0.6)
- **Repository:** https://github.com/juce-framework/JUCE (pinned tag `9.0.6` in `cmake/FetchJuce.cmake`)
- **Copyright:** Raw Material Software Limited
- **License:** Dual-licensed under the GNU Affero General Public License v3.0 (AGPLv3) and the JUCE 9 Commercial End User Licence Agreement.
  - AGPLv3: https://www.gnu.org/licenses/agpl-3.0.en.html
  - JUCE 9 Licence: https://juce.com/legal/juce-9-licence/

When building MIXING DOCTOR (`MD_ENABLE_JUCE=ON`), CMake fetches JUCE 9.0.6 via `FetchContent` (or uses `-DMD_JUCE_PATH=<local_checkout>`) and links against `juce::juce_audio_utils`. Ensure your distribution complies with either the AGPLv3 terms or an active JUCE 9 commercial license.

## 2. Standard & System Dependencies
- **C++20 Standard Library / POSIX Sockets (`AF_UNIX`, `flock`, `poll`, `pthread`)**: Provided by the host OS / Apple Xcode SDK / GNU libstdc++ or LLVM libc++.
- **Apple macOS Frameworks** (when building AUv2 on macOS): `AudioToolbox`, `AudioUnit`, `CoreAudio`, `CoreFoundation`, `Cocoa`, `Accelerate`, `Metal` (linked via JUCE module targets under Apple SDK license terms).
