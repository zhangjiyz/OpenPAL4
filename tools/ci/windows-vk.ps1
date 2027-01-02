param([Parameter(Mandatory=$true)][string]$OutputDir,[ValidateSet('x64','arm64')][string]$Architecture='x64')
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$repo = (Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
if (-not $env:RUNNER_TEMP) { throw 'RUNNER_TEMP is required' }
$work = Join-Path $env:RUNNER_TEMP ("openpal4-win-" + [guid]::NewGuid().ToString("N").Substring(0,8))
New-Item -ItemType Directory -Path $work | Out-Null
function Get-VerifiedDependency([string]$Url, [string]$File, [string]$Digest) {
    $path = Join-Path $work $File
    curl.exe -fsSL --retry 3 $Url -o $path
    if ($LASTEXITCODE -ne 0 -or (Get-FileHash -LiteralPath $path).Hash -ne $Digest) {
        throw "Cannot verify $File"
    }
    if ($File.EndsWith('.zip')) {
        Expand-Archive -LiteralPath $path -DestinationPath "$work/$([IO.Path]::GetFileNameWithoutExtension($File))"
    }
}
if ($Architecture -eq 'x64') {
    Get-VerifiedDependency 'https://github.com/libsdl-org/SDL/releases/download/release-2.32.10/SDL2-devel-2.32.10-VC.zip' 'sdl.zip' 'af347939395a58b365846aaea27391e69f9ec9d4dd650d6ac40802159b418a6e'
    Get-VerifiedDependency 'https://github.com/libsdl-org/SDL_mixer/releases/download/release-2.8.1/SDL2_mixer-devel-2.8.1-VC.zip' 'mixer.zip' '12dc2bb724afaf19bcc23fdd7e6fcdcf40274edf13b8c6ec3723089a72537832'
    $env:PAL4_SDL2_ROOT = "$work/sdl/SDL2-2.32.10"
    $sdlConfigDir = Join-Path $env:PAL4_SDL2_ROOT 'cmake'
    $env:PAL4_SDL_MIXER_ROOT = "$work/mixer/SDL2_mixer-2.8.1"
    Get-VerifiedDependency 'https://github.com/mpv-player/mpv/releases/download/v0.42.0/libmpv-v0.42.0-x86_64-w64-mingw32-lgpl.zip' 'mpv.zip' '8e5f77430efc53ef175804ba6618527e3af0448a0dcabf04d3cc72659d1a6fce'
    $machine = 'x64'
    $generatorArchitecture = 'x64'
} else {
    # SDL's VC binary archives do not publish ARM64 libraries. Build the same
    # pinned releases with the VS ARM64 cross tools; SDL_mixer's gitlinks pin
    # its codec sources, including the dynamically loaded libxmp.
    $sdlArchive = Join-Path $work 'SDL2-2.32.10.tar.gz'
    curl.exe -fsSL --retry 3 'https://github.com/libsdl-org/SDL/releases/download/release-2.32.10/SDL2-2.32.10.tar.gz' -o $sdlArchive
    if ($LASTEXITCODE -ne 0 -or (Get-FileHash -LiteralPath $sdlArchive).Hash -ne '5f5993c530f084535c65a6879e9b26ad441169b3e25d789d83287040a9ca5165') { throw 'Cannot verify SDL2 source' }
    $sdlSource = Join-Path $work 'SDL2-source'
    New-Item -ItemType Directory -Path $sdlSource | Out-Null
    & tar.exe -xzf $sdlArchive -C $sdlSource --strip-components=1
    if ($LASTEXITCODE -ne 0) { throw 'SDL2 source extraction failed' }
    $env:PAL4_SDL2_ROOT = Join-Path $work 'SDL2-arm64'
    & cmake -S $sdlSource -B (Join-Path $work 'SDL2-build') -G 'Visual Studio 17 2022' -A ARM64 `
        -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TEST=OFF -DSDL_TESTS=OFF -DSDL_INSTALL=ON "-DCMAKE_INSTALL_PREFIX=$env:PAL4_SDL2_ROOT"
    if ($LASTEXITCODE -ne 0) { throw 'SDL2 ARM64 configure failed' }
    & cmake --build (Join-Path $work 'SDL2-build') --config Release --target install --parallel 2
    if ($LASTEXITCODE -ne 0) { throw 'SDL2 ARM64 build/install failed' }

    $mixerSource = Join-Path $work 'SDL_mixer-source'
    & git clone --no-checkout https://github.com/libsdl-org/SDL_mixer.git $mixerSource
    if ($LASTEXITCODE -ne 0) { throw 'SDL_mixer source clone failed' }
    & git -C $mixerSource checkout --detach 171eb2d420d5643e4ee11514a06e04a41a463bbd
    if ($LASTEXITCODE -ne 0) { throw 'SDL_mixer source checkout failed' }
    & git -C $mixerSource submodule update --init --recursive
    if ($LASTEXITCODE -ne 0) { throw 'SDL_mixer codec source checkout failed' }
    $env:PAL4_SDL_MIXER_ROOT = Join-Path $work 'SDL2_mixer-arm64'
    $mixerBuild = Join-Path $work 'SDL2_mixer-build'
    $sdlConfig = Get-ChildItem -LiteralPath $env:PAL4_SDL2_ROOT -Filter SDL2Config.cmake -File -Recurse | Select-Object -First 1
    if (-not $sdlConfig) { throw 'SDL2 ARM64 CMake package missing after install' }
    $sdlConfigDir = $sdlConfig.DirectoryName
    & cmake -S $mixerSource -B $mixerBuild -G 'Visual Studio 17 2022' -A ARM64 `
        "-DSDL2_DIR=$($sdlConfig.DirectoryName)" -DSDL2MIXER_INSTALL=ON -DSDL2MIXER_SAMPLES=OFF `
        -DSDL2MIXER_VENDORED=ON -DSDL2MIXER_MOD_XMP_SHARED=ON -DSDL2MIXER_DEPS_SHARED=OFF `
        "-DCMAKE_INSTALL_PREFIX=$env:PAL4_SDL_MIXER_ROOT"
    if ($LASTEXITCODE -ne 0) { throw 'SDL2_mixer ARM64 configure failed' }
    & cmake --build $mixerBuild --config Release --target install --parallel 2
    if ($LASTEXITCODE -ne 0) { throw 'SDL2_mixer ARM64 build/install failed' }
    New-Item -ItemType Directory -Force -Path "$env:PAL4_SDL_MIXER_ROOT/lib/arm64/optional" | Out-Null
    $mixerDll = Get-ChildItem -LiteralPath $env:PAL4_SDL_MIXER_ROOT -Filter SDL2_mixer.dll -File -Recurse | Select-Object -First 1
    $mixerLib = Get-ChildItem -LiteralPath $env:PAL4_SDL_MIXER_ROOT -Filter SDL2_mixer.lib -File -Recurse | Select-Object -First 1
    $xmpDll = Get-ChildItem -LiteralPath $env:PAL4_SDL_MIXER_ROOT -Filter libxmp.dll -File -Recurse | Select-Object -First 1
    if (-not $mixerDll -or -not $mixerLib -or -not $xmpDll) { throw 'SDL2_mixer ARM64 install is missing SDL2_mixer or libxmp' }
    Copy-Item -LiteralPath $mixerDll.FullName -Destination "$env:PAL4_SDL_MIXER_ROOT/lib/arm64/SDL2_mixer.dll"
    Copy-Item -LiteralPath $mixerLib.FullName -Destination "$env:PAL4_SDL_MIXER_ROOT/lib/arm64/SDL2_mixer.lib"
    Copy-Item -LiteralPath $xmpDll.FullName -Destination "$env:PAL4_SDL_MIXER_ROOT/lib/arm64/optional/libxmp.dll"
    Copy-Item -LiteralPath (Join-Path $mixerSource 'external/libxmp/docs/COPYING') -Destination "$env:PAL4_SDL_MIXER_ROOT/lib/arm64/optional/LICENSE.xmp.txt"
    Copy-Item -LiteralPath (Join-Path $mixerSource 'LICENSE.txt') -Destination "$env:PAL4_SDL_MIXER_ROOT/LICENSE.txt"
    Copy-Item -LiteralPath (Join-Path $sdlSource 'LICENSE.txt') -Destination "$env:PAL4_SDL2_ROOT/LICENSE.txt"
    $mpvDigest = 'e5092a8ec0878127fcac2c33d15c566c569bd9dcf13cee4829ae91a2770abbcb'
    Get-VerifiedDependency 'https://github.com/mpv-player/mpv/releases/download/v0.42.0/libmpv-v0.42.0-aarch64-w64-mingw32-lgpl.zip' 'mpv.zip' $mpvDigest
    $machine = 'arm64'
    $generatorArchitecture = 'ARM64'
}
Get-VerifiedDependency 'https://sdk.lunarg.com/sdk/download/1.4.363.0/windows/vulkansdk-windows-X64-1.4.363.0.exe' 'sdk.exe' '94a82d378f7a5e3e54c9db7d2fb7016af136e14ac0a18dbf0f2f67a36352d141'
$env:VULKAN_SDK = "$work\Vulkan"
& "$work\sdk.exe" --root $env:VULKAN_SDK --accept-licenses --default-answer --confirm-command install copy_only=1 | Out-Host
if ($LASTEXITCODE -ne 0 -or !(Test-Path "$env:VULKAN_SDK/Bin/glslc.exe")) { throw 'Vulkan SDK installation failed' }
$env:PAL4_MPV_ROOT = "$work/mpv"
# mpv ships a MinGW import library. Generate the MSVC equivalent from its DLL exports.
$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products '*' -version '[17.0,18.0)' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if ($Architecture -eq 'arm64') {
    $vsArm = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products '*' -version '[17.0,18.0)' -requires Microsoft.VisualStudio.Component.VC.Tools.ARM64 -property installationPath
    if (-not $vsArm) { throw 'Visual Studio ARM64 C++ tools are required (Microsoft.VisualStudio.Component.VC.Tools.ARM64)' }
    $vs = $vsArm
}
$version = (Get-Content "$vs/VC/Auxiliary/Build/Microsoft.VCToolsVersion.default.txt" -Raw).Trim()
$bin = "$vs/VC/Tools/MSVC/$version/bin/Hostx64/$machine"
$mpvDll = Get-ChildItem -LiteralPath $work -Filter libmpv-2.dll -File -Recurse | Select-Object -First 1
if (-not $mpvDll) { throw 'libmpv-2.dll missing from verified package' }
$exports = & "$bin/dumpbin.exe" /nologo /exports $mpvDll.FullName | ForEach-Object {
    if ($_ -match '^\s*\d+\s+[0-9A-F]+\s+[0-9A-F]+\s+(mpv_\w+)') { $Matches[1] }
}
if ($LASTEXITCODE -ne 0 -or $exports -notcontains 'mpv_create') { throw 'Invalid libmpv exports' }
@('LIBRARY libmpv-2.dll', 'EXPORTS') + $exports | Set-Content "$work/mpv/mpv.def" -Encoding ascii
& "$bin/lib.exe" /nologo "/machine:$machine" "/def:$work/mpv/mpv.def" "/out:$work/mpv/mpv.lib"
if ($LASTEXITCODE -ne 0) { throw 'mpv.lib generation failed' }
if ($Architecture -eq 'arm64') {
    # The SDK installer is x64, so its import library cannot be linked into
    # ARM64 code. Preserve the official loader export set and regenerate the
    # import records for ARM64 with the same MSVC toolset.
    $hostBin = "$vs/VC/Tools/MSVC/$version/bin/Hostx64/x64"
    $vulkanDef = Join-Path $work 'vulkan-arm64.def'
    $vulkanExports = & "$hostBin/dumpbin.exe" /nologo /linkermember:1 "$env:VULKAN_SDK/Lib/vulkan-1.lib" | ForEach-Object {
        if ($_ -match '^\s*[0-9A-Fa-f]+\s+(vk[A-Za-z0-9_]+)\s*$') { $Matches[1] }
    } | Sort-Object -Unique
    if ($LASTEXITCODE -ne 0 -or $vulkanExports.Count -lt 100 -or $vulkanExports -notcontains 'vkCreateInstance') { throw 'Cannot read Vulkan loader exports from the SDK import library' }
    @('LIBRARY vulkan-1.dll', 'EXPORTS') + $vulkanExports | Set-Content $vulkanDef -Encoding ascii
    $vulkanLibrary = Join-Path $work 'vulkan-arm64.lib'
    & "$hostBin/lib.exe" /nologo /machine:arm64 "/def:$vulkanDef" "/out:$vulkanLibrary"
    if ($LASTEXITCODE -ne 0) { throw 'ARM64 Vulkan import library generation failed' }
}
$build = Join-Path $work 'build'
New-Item -ItemType Directory -Force -Path $build,$OutputDir | Out-Null
$arguments = @('-S', "$repo/game/ports/windows_vulkan", '-B', $build, '-G', 'Visual Studio 17 2022', '-A', $generatorArchitecture,
    '-DBUILD_TESTING=OFF', '-DPAL4_VULKAN_PLAYER=ON', '-DPAL4_VULKAN_SCENE=ON', '-DPAL4_VULKAN_SDL=ON',
    '-DPAL4_VULKAN_RMLUI=ON', '-DPAL4_VULKAN_LIBRW=ON', "-DSDL2_DIR=$sdlConfigDir",
    "-DPAL4_WINDOWS_ARCHITECTURE=$Architecture", "-DPAL4_SDL_MIXER_ROOT=$env:PAL4_SDL_MIXER_ROOT", "-DPAL4_MPV_ROOT=$env:PAL4_MPV_ROOT")
if ($Architecture -eq 'arm64') { $arguments += "-DVulkan_LIBRARY=$vulkanLibrary" }
& cmake @arguments
if ($LASTEXITCODE -ne 0) { throw 'CMake configure failed' }
& cmake --build $build --config Release --target pal4-windows-vulkan --parallel 2
if ($LASTEXITCODE -ne 0) { throw 'CMake build failed' }
$runtime = Join-Path $build 'Release'
$files = @('pal4-windows-vulkan.exe','SDL2.dll','SDL2_mixer.dll','libxmp.dll','LICENSE.xmp.txt',
    'atomic_basic.vert.spv','atomic_basic.frag.spv','combat_oldtv.frag.spv','scene_invert.frag.spv','scene_blur.frag.spv')
foreach ($file in $files) {
    $source = Join-Path $runtime $file
    if (-not (Test-Path -LiteralPath $source -PathType Leaf)) { throw "Missing runtime file: $source" }
    Copy-Item -LiteralPath $source -Destination $OutputDir -Force
}
$mpv = @(Get-ChildItem -LiteralPath $work -Filter libmpv-2.dll -File -Recurse | Select-Object -First 1)
if ($mpv.Count -ne 1) { throw 'Expected exactly one libmpv runtime DLL' }
Copy-Item -LiteralPath $mpv[0].FullName -Destination (Join-Path $OutputDir 'libmpv-2.dll') -Force
Copy-Item -LiteralPath "$work/mpv/LICENSE.LGPL","$repo/LICENSE","$repo/docs/THIRD_PARTY_NOTICES.md" -Destination $OutputDir
Copy-Item -LiteralPath "$env:PAL4_SDL2_ROOT/LICENSE.txt" -Destination "$OutputDir/LICENSE.SDL2.txt"
Copy-Item -LiteralPath "$env:PAL4_SDL_MIXER_ROOT/LICENSE.txt" -Destination "$OutputDir/LICENSE.SDL2_mixer.txt"
foreach ($pe in Get-ChildItem -LiteralPath $OutputDir -File | Where-Object Extension -in @('.exe','.dll')) {
    $stream = [IO.File]::OpenRead($pe.FullName)
    try {
        $reader = [IO.BinaryReader]::new($stream)
        if ($reader.ReadUInt16() -ne 0x5a4d) { throw "Invalid PE file: $($pe.Name)" }
        $stream.Position = 0x3c
        $peOffset = $reader.ReadInt32()
        $stream.Position = $peOffset
        if ($reader.ReadUInt32() -ne 0x00004550) { throw "Invalid PE signature: $($pe.Name)" }
        $actualMachine = $reader.ReadUInt16()
        $expectedMachine = if ($Architecture -eq 'arm64') { 0xaa64 } else { 0x8664 }
        if ($actualMachine -ne $expectedMachine) { throw "$($pe.Name) has PE machine 0x$($actualMachine.ToString('x4')); expected $Architecture" }
    } finally { $stream.Dispose() }
}
Get-ChildItem $OutputDir -File | Sort-Object Name | ForEach-Object {
    "{0}  {1}" -f (Get-FileHash -LiteralPath $_.FullName).Hash.ToLowerInvariant(),$_.Name
} | Set-Content "$OutputDir/SHA256SUMS.txt" -Encoding ascii
