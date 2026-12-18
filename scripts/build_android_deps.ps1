$ErrorActionPreference = 'Stop'

$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$RootDir = (Resolve-Path (Join-Path $ScriptDir "..")).Path
if (-not $env:ANDROID_NDK_HOME) { throw 'Set ANDROID_NDK_HOME to the Android NDK directory' }
$NdkHome = $env:ANDROID_NDK_HOME
$AndroidAbi = "arm64-v8a"
$AndroidPlatform = "android-26"
$BuildType = "Release"

$CmakeExe = (Get-Command cmake.exe).Source
$NinjaExe = (Get-Command ninja.exe).Source

$Prefix = Join-Path $RootDir "android-deps\$AndroidAbi"
$BuildDir = Join-Path $RootDir "build-deps-android\$AndroidAbi"
$SrcDir = Join-Path $RootDir "build-deps-src"
$Toolchain = Join-Path $NdkHome "build\cmake\android.toolchain.cmake"

if (-not (Test-Path $Toolchain)) {
    throw "Android NDK toolchain not found at $Toolchain"
}

New-Item -ItemType Directory -Force -Path $Prefix, $BuildDir, $SrcDir | Out-Null

$PrefixForward = $Prefix -replace '\\','/'
$ToolchainForward = $Toolchain -replace '\\','/'
$NinjaForward = $NinjaExe -replace '\\','/'

$CommonArgs = @(
    "-G", "Ninja",
    "-DCMAKE_MAKE_PROGRAM=$NinjaForward",
    "-DCMAKE_TOOLCHAIN_FILE=$ToolchainForward",
    "-DANDROID_ABI=$AndroidAbi",
    "-DANDROID_PLATFORM=$AndroidPlatform",
    "-DCMAKE_BUILD_TYPE=$BuildType",
    "-DCMAKE_INSTALL_PREFIX=$PrefixForward",
    "-DCMAKE_PREFIX_PATH=$PrefixForward",
    "-DCMAKE_FIND_ROOT_PATH=$PrefixForward",
    "-DCMAKE_FIND_ROOT_PATH_MODE_LIBRARY=BOTH",
    "-DCMAKE_FIND_ROOT_PATH_MODE_INCLUDE=BOTH",
    "-DCMAKE_FIND_ROOT_PATH_MODE_PACKAGE=BOTH"
)

function Invoke-CMakeBuild {
    param([string]$Name, [string]$Source, [string]$Build, [string[]]$ExtraArgs)
    Write-Host "`n=== Building $Name ==="
    New-Item -ItemType Directory -Force -Path $Build | Out-Null
    & $CmakeExe -S $Source -B $Build @CommonArgs @ExtraArgs
    if ($LASTEXITCODE -ne 0) { throw "CMake configure failed for $Name" }
    & $NinjaExe -C $Build
    if ($LASTEXITCODE -ne 0) { throw "Ninja build failed for $Name" }
    & $NinjaExe -C $Build install
    if ($LASTEXITCODE -ne 0) { throw "Ninja install failed for $Name" }
}

# 1. libogg
if (-not (Test-Path "$Prefix\lib\libogg.so")) {
    $src = Join-Path $SrcDir "ogg"
    if (-not (Test-Path $src)) { git clone --depth 1 --branch v1.3.5 https://github.com/xiph/ogg.git $src }
    Invoke-CMakeBuild "libogg" $src (Join-Path $BuildDir "ogg") @("-DBUILD_SHARED_LIBS=ON", "-DINSTALL_DOCS=OFF")
} else { Write-Host "libogg already built." }

# 2. libvorbis
if (-not (Test-Path "$Prefix\lib\libvorbis.so")) {
    $src = Join-Path $SrcDir "vorbis"
    if (-not (Test-Path $src)) { git clone --depth 1 --branch v1.3.7 https://github.com/xiph/vorbis.git $src }
    Invoke-CMakeBuild "libvorbis" $src (Join-Path $BuildDir "vorbis") @("-DBUILD_SHARED_LIBS=ON")
} else { Write-Host "libvorbis already built." }

# 3. libtheora
if (-not (Test-Path "$Prefix\lib\libtheora.so")) {
    $src = Join-Path $SrcDir "theora"
    if (-not (Test-Path $src)) { git clone --depth 1 --branch v1.1.1 https://github.com/xiph/theora.git $src }
    $theoraCmake = @'
cmake_minimum_required(VERSION 3.15)
project(theora C)
include(GNUInstallDirs)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
find_package(Ogg REQUIRED)
if (TARGET Ogg::Ogg)
    set(OGG_TARGET Ogg::Ogg)
elseif (TARGET Ogg::ogg)
    set(OGG_TARGET Ogg::ogg)
else()
    set(OGG_TARGET ${OGG_LIBRARIES})
endif()
set(THEORA_COMMON_SOURCES
    lib/apiwrapper.c lib/bitpack.c lib/cpu.c lib/dequant.c lib/fragment.c
    lib/idct.c lib/info.c lib/internal.c lib/state.c lib/quant.c
)
set(THEORA_DEC_SOURCES lib/decapiwrapper.c lib/decinfo.c lib/decode.c lib/huffdec.c)
set(THEORA_ENC_SOURCES
    lib/analyze.c lib/encapiwrapper.c lib/encfrag.c lib/encinfo.c lib/encode.c
    lib/enquant.c lib/fdct.c lib/huffenc.c lib/mathops.c lib/mcenc.c lib/rate.c lib/tokenize.c
)
set(THEORA_HEADERS include/theora/codec.h include/theora/theora.h include/theora/theoradec.h include/theora/theoraenc.h)
add_library(theora-common OBJECT ${THEORA_COMMON_SOURCES})
target_include_directories(theora-common PUBLIC include ${OGG_INCLUDE_DIRS})
add_library(theora-dec OBJECT ${THEORA_DEC_SOURCES})
target_include_directories(theora-dec PUBLIC include ${OGG_INCLUDE_DIRS})
add_library(theora-enc OBJECT ${THEORA_ENC_SOURCES})
target_include_directories(theora-enc PUBLIC include ${OGG_INCLUDE_DIRS})
add_library(theora SHARED $<TARGET_OBJECTS:theora-common> $<TARGET_OBJECTS:theora-dec> $<TARGET_OBJECTS:theora-enc>)
target_link_libraries(theora PUBLIC ${OGG_TARGET} m)
target_include_directories(theora PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include> $<INSTALL_INTERFACE:include>)
add_library(theoradec SHARED $<TARGET_OBJECTS:theora-common> $<TARGET_OBJECTS:theora-dec>)
target_link_libraries(theoradec PUBLIC ${OGG_TARGET} m)
target_include_directories(theoradec PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include> $<INSTALL_INTERFACE:include>)
install(TARGETS theora theoradec LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}" ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
install(FILES ${THEORA_HEADERS} DESTINATION include/theora)
'@
    Set-Content -Path (Join-Path $src "CMakeLists.txt") -Value $theoraCmake -Encoding ASCII
    Invoke-CMakeBuild "libtheora" $src (Join-Path $BuildDir "theora") @("-DBUILD_SHARED_LIBS=ON")
} else { Write-Host "libtheora already built." }

# 4. liblzo2
if (-not (Test-Path "$Prefix\lib\liblzo2.so")) {
    $src = Join-Path $SrcDir "lzo-2.10"
    if (-not (Test-Path $src)) {
        $tgz = Join-Path $SrcDir "lzo-2.10.tar.gz"
        curl.exe -fsSL -o $tgz "https://www.oberhumer.com/opensource/lzo/download/lzo-2.10.tar.gz"
        if ($LASTEXITCODE -or (Get-FileHash $tgz -Algorithm SHA256).Hash -ne 'C0F892943208266F9B6543B3AE308FAB6284C5C90E627931446FB49B4221A072') {
            throw 'Cannot verify LZO 2.10 download'
        }
        tar.exe -xzf $tgz -C $SrcDir
        if ($LASTEXITCODE) { throw 'Cannot unpack LZO' }
    }
    Invoke-CMakeBuild "liblzo2" $src (Join-Path $BuildDir "lzo") @("-DENABLE_SHARED=ON", "-DENABLE_STATIC=ON")
} else { Write-Host "liblzo2 already built." }

# 5. SDL2
if (-not (Test-Path "$Prefix\lib\libSDL2.so")) {
    $src = Join-Path $SrcDir "SDL2"
    if (-not (Test-Path $src)) { git clone --depth 1 --branch release-2.30.8 https://github.com/libsdl-org/SDL.git $src }
    Invoke-CMakeBuild "SDL2" $src (Join-Path $BuildDir "SDL2") @("-DSDL_SHARED=ON", "-DSDL_STATIC=OFF", "-DSDL_TEST=OFF")
} else { Write-Host "SDL2 already built." }

# 6. OpenAL Soft
if (-not (Test-Path "$Prefix\lib\libopenal.so")) {
    $src = Join-Path $SrcDir "openal-soft"
    if (-not (Test-Path $src)) { git clone --depth 1 --branch 1.23.1 https://github.com/kcat/openal-soft.git $src }
    # OpenAL 1.23.1 passes an unquoted absolute path through LINK_FLAGS.
    # Let CMake escape the single linker argument for paths containing spaces.
    $cmakeFile = Join-Path $src 'CMakeLists.txt'
    $contents = [IO.File]::ReadAllText($cmakeFile)
    $original = 'LINK_FLAGS " -Wl,--version-script=${OpenAL_SOURCE_DIR}/libopenal.version"'
    if ($contents.Contains($original)) {
        $fixed = $contents.Replace($original, 'LINK_OPTIONS "-Wl,--version-script=${OpenAL_SOURCE_DIR}/libopenal.version"')
        [IO.File]::WriteAllText($cmakeFile, $fixed, [Text.UTF8Encoding]::new($false))
    }
    Invoke-CMakeBuild "OpenAL Soft" $src (Join-Path $BuildDir "openal-soft") @(
        "-DLIBTYPE=SHARED", "-DALSOFT_UTILS=OFF", "-DALSOFT_EXAMPLES=OFF",
        "-DALSOFT_TESTS=OFF", "-DALSOFT_BACKEND_OPENSL=ON", "-DALSOFT_BACKEND_AAUDIO=OFF"
    )
} else { Write-Host "OpenAL Soft already built." }

Write-Host "`n=== All 6 Android ARM64 dependencies built successfully! ==="
Get-ChildItem "$Prefix\lib" -Filter "*.so*" | Select-Object Name, Length | Format-Table -AutoSize
