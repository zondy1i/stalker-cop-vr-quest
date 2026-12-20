# Building Call of Pripyat VR for Meta Quest

For playing the game, see [installation](README.md#installation). This guide builds a development APK on Windows x64 for ARM64 Quest devices.

## What’s in this repository

The repository contains the Quest port as editable source files over [CWR-Ports/xray-16-mobile at a38de55](https://github.com/CWR-Ports/xray-16-mobile/tree/a38de55d4f684b1919b471e59ac842692beb76a2). The preparation script fetches this revision and the pinned dependencies, patches LuaJIT and luabind, and copies tracked Quest files into `.work/engine`. Keep your edits in the top-level source directories. The entire `.work` folder is local build output.

| Area | Source |
| --- | --- |
| OpenXR, input, gameplay and rendering | `src/` |
| Launcher, Android resources and packaging | `android/` |
| Shader and UI source changes | `res/gamedata/` |
| Native dependency changes | `Externals/`, `cmake/`, `scripts/` |
| Regression tests | `tests/` |

The repository excludes the original game data, packaged VR assets, private signing keys and profiling data. For a playable build you need the [Alpha 3 APK](https://github.com/zondy1i/stalker-cop-vr-quest/releases/download/v0.1.0-alpha.3/CoPVR-Quest-Alpha3.apk) for its VR overlay and your own copy of Call of Pripyat 1.6.02 on the headset. You can compile the native library without the APK.

## Tools

- Visual Studio 2022 Build Tools with Desktop development with C++, the Windows SDK, CMake 3.23 or newer (3.x) and Ninja. LuaJIT builds helper programs with the host compiler.
- Git, Python 3.10+, JDK 17 or 21, PowerShell, `curl.exe` and `tar.exe`. Put `java` and `javac` on PATH.
- Android SDK Platform 34, Build Tools 34.0.0 and NDK 26.1.10909125. Gradle is supplied by the upstream wrapper.

## First build

Open **Developer PowerShell for VS 2022** with the x64 tools. Run the following in a short working path. Adjust the SDK and APK locations for your machine.

```powershell
git clone https://github.com/zondy1i/stalker-cop-vr-quest.git
cd stalker-cop-vr-quest
$env:ANDROID_HOME = "$env:LOCALAPPDATA\Android\Sdk"
$env:ANDROID_NDK_HOME = "$env:ANDROID_HOME\ndk\26.1.10909125"
Get-Command cl.exe, cmake.exe, ninja.exe, java.exe, javac.exe, git.exe, python.exe

python tools/prepare.py --apk "$HOME\Downloads\CoPVR-Quest-Alpha3.apk"
.\.work\engine\scripts\build_android_deps.ps1
python tools/import-openxr.py
.\tools\build-quest.ps1 -Jobs 8
```

The dependency script builds Ogg, Vorbis, Theora, LZO, SDL2 and OpenAL Soft. The OpenXR script downloads the Khronos Android loader 1.1.65 from Maven Central and checks SHA-256. For an existing download, pass the local AAR path to the script.

The result is `.work\engine\android\app\build\outputs\apk\debug\OpenXRay.apk`. This uses a release-mode native build without private PGO data and a locally signed Android debug package. Expect a different signature and hash from the published build. The package ID is `org.openxray`. Use a separate test device or a compatible development install. Back up saves before replacing any installed build.

For a native-only build, omit `--apk` and its path, then replace the last command with the following.

```powershell
.\tools\build-quest.ps1 -ConfigureOnly
cmake --build .work/engine/build-quest --target xr_3da -j 8
```

## Edit and test

Run `python tools/prepare.py` again after editing port sources. Stage new files first so the script can find them. It reuses existing checkouts and preserves the imported VR archive. If you remove or rename files, prepare a fresh work tree to avoid stale copies.

For changes to shaders or UI files, repack the overlay before building. Use a clean local folder for the first extraction. Only extract the VR archive from a trusted release. Keep all assets inside `.work`.

```powershell
python -m zipfile -e .work/engine/android/app/src/main/assets/copvr.zip .work/overlay
Copy-Item -Recurse -Force res/gamedata/* .work/overlay/gamedata/
python .work/engine/android/tools/pack_quest_overlay.py .work/overlay
```

After preparing the tree with VR assets, run the launcher tests and build again.

```powershell
python .work/engine/tests/copvr_launcher_modes.py
.\tools\build-quest.ps1 -Jobs 8
```

The launcher test checks presets, comfort options, translations, folder detection, VR file installation and save preservation using temporary files. Test rendering and motion on a headset. Include the device and test conditions in your [pull request](CONTRIBUTING.md).
