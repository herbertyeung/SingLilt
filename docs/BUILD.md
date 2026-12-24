macOS native builds and local distribution are documented in [MACOS.md](MACOS.md). The Windows instructions below remain applicable on Windows.

# Building SingLilt

## Requirements

The desktop app targets Windows 10/11 x64. The maintained local build uses Visual Studio 2026, the Desktop development with C++ workload, a Windows SDK, CMake 3.30+, PowerShell 7 and Python 3.12+.

`setup.ps1` downloads Qt 6.8.3, FluidSynth, the piano/GM sound banks and the CPU OMR and Whisper runtimes with their models into `build/_deps`. Audio separation requires `-WithAnalysis`. Both Windows editions include the CPU fallback. GPU downloads are opt-in under Options → AI. Recognition itself does not download components.

```powershell
pwsh -NoProfile -File scripts/setup.ps1 -SkipBuild
pwsh -NoProfile -File scripts/build.ps1 -Configuration Release
```

Open `build/SingLilt.slnx` for the complete solution; `SingLilt.slnf` is an optional project filter. Headers are included in their target source lists. Do not create another build directory just to change configuration.

The application's build step deploys Qt DLLs and plugins with `windeployqt`, whether built from Visual Studio or the command line. Debug gets the `d` libraries and `platforms/qwindowsd.dll`; Release gets the release libraries. Run the executable from `build/bin/Debug` or `build/bin/Release` without adding the Qt SDK to PATH.

## Core tests

The core target uses the C++ standard library only. It can be built without Qt, SoundFonts or model downloads:

```powershell
pwsh -NoProfile -File scripts/build.ps1 -CoreOnly -Configuration Debug
```

Outside Windows, Linux and macOS, only the core target is supported:

```sh
cmake -S . -B build -DSINGLILT_BUILD_APP=OFF
cmake --build build
ctest --test-dir build --output-on-failure
```

Return to the app with `cmake --preset vs2026`; that preset explicitly turns `SINGLILT_BUILD_APP` back on.

## Desktop checks

```powershell
ctest --test-dir build -C Release --output-on-failure
ctest --test-dir build -C Release -L ci --output-on-failure
ctest --test-dir build -C Release -R SingLiltMusicXml --output-on-failure
```

Use `scripts/build.ps1 -Configuration Release -CiTests` on machines without audio hardware. It sets `SINGLILT_TEST_AUDIO_OUTPUT=OFF` while retaining the language-switching and project-package UI/storage checks. Reports explicitly record `audioOutputTested=false`. The `ci` label alone does not change this setting.

Normal `scripts/build.ps1` builds set `SINGLILT_TEST_AUDIO_OUTPUT=ON` and also verify playback across language switches and opening packaged audio sources. For direct CMake use, select the setting explicitly with `cmake --preset vs2026 -DSINGLILT_TEST_AUDIO_OUTPUT=ON`. Local checks also cover transport, rendering, persistence, recognition workflow and editing. Diagnostics store their settings and reports under `build`, separate from normal preferences.

Two legacy recognition regressions use a private score image. They are registered only when `build/private-fixtures/buxia.png` is present; `SINGLILT_PRIVATE_FIXTURES` can point to another local fixture directory. These files are not distributed. Keep this coverage distinction in test reports.

## Formatting

Run `clang-format -i` on the C++ files you changed. The repository uses Allman braces and four-space indentation. No broad formatting commit is needed for a small fix.

## Optional PianoNative output

Both the editor keyboard and the piano dialog support live recording in a standard build using the sampled piano. Enabling PianoNative switches both input surfaces to its audio and capture engine. Score playback keeps its own instrument selection. Standard builds do not download or bundle the SDK. To enable it, point CMake at a PianoNative checkout with a populated `dist` directory. On Windows, add the Qt Multimedia module to the existing Qt installation first.

```powershell
cmake --preset vs2026 -DSINGLILT_PIANO_NATIVE_ROOT=D:/SourceCodes/Musics/PianoNative
cmake --build build --config Release --target SingLilt
```

The build stages the shared library, `instruments.htbank`, and sample credits in `piano/` beside the executable. For a Linux development build, use the `linux` preset and a Linux x64 SDK. Clear `SINGLILT_PIANO_NATIVE_ROOT` to return to a build without the SDK.

To include the SDK in a Windows portable package, set `SINGLILT_PIANO_NATIVE_LICENSE` to the DLL redistribution license when configuring, build Release, and run `scripts/package.ps1 -IncludePiano`. Standard packages omit the SDK.
