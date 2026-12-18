param(
    [int]$Jobs = 8,
    [switch]$ConfigureOnly
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot/../.work/engine").Path
$ndk = (Resolve-Path $env:ANDROID_NDK_HOME).Path
$prefix = (Resolve-Path "$root/android-deps/arm64-v8a").Path.Replace('\','/')
$build = "$root/build-quest"
$toolchain = "$ndk/build/cmake/android.toolchain.cmake"
$runtime = "$ndk/toolchains/llvm/prebuilt/windows-x86_64/sysroot/usr/lib/aarch64-linux-android/libc++_shared.so"
Copy-Item -LiteralPath $runtime -Destination "$prefix/lib" -Force
$flags = @(
    '-G', 'Ninja', "-DCMAKE_TOOLCHAIN_FILE=$toolchain",
    '-DANDROID_ABI=arm64-v8a', '-DANDROID_PLATFORM=android-26', '-DANDROID_STL=c++_shared',
    '-DCMAKE_BUILD_TYPE=ReleaseMasterGold', '-DBUILD_SHARED_LIBS=OFF', '-DXRAY_USE_LUAJIT=ON',
    '-DXRAY_ANDROID_THINLTO=ON', '-DXRAY_ANDROID_PGO_MODE=OFF',
    '-DCMAKE_POSITION_INDEPENDENT_CODE=ON', "-DCMAKE_PREFIX_PATH=$prefix",
    "-DCMAKE_FIND_ROOT_PATH=$prefix", '-DCMAKE_FIND_ROOT_PATH_MODE_PACKAGE=BOTH',
    '-DCMAKE_FIND_ROOT_PATH_MODE_INCLUDE=BOTH', '-DCMAKE_FIND_ROOT_PATH_MODE_LIBRARY=BOTH'
)
cmake -S $root -B $build @flags
if ($LASTEXITCODE) { throw 'Quest configure failed' }
if ($ConfigureOnly) { return }
cmake --build $build --target xr_3da -j $Jobs
if ($LASTEXITCODE) { throw 'Quest native build failed' }
Push-Location "$root/android"
try {
    .\gradlew.bat :app:assembleDebug
    if ($LASTEXITCODE) { throw 'APK build failed' }
} finally {
    Pop-Location
}
Write-Output "$root/android/app/build/outputs/apk/debug/OpenXRay.apk"
