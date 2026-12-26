param([Parameter(Mandatory=$true)][string]$AndroidJar,
      [string]$NativeLibraryDir)
$ErrorActionPreference = 'Stop'
$java = (Get-Command java).Source
$javac = (Get-Command javac).Source
$scratch = Join-Path ([IO.Path]::GetTempPath()) ('openpal4-gitee-test-' + [Guid]::NewGuid())
New-Item -ItemType Directory -Path $scratch | Out-Null
try {
    $buildConfig = Join-Path $scratch 'BuildConfig.java'
    'package org.pal4.port; class AndroidLauncherActivity {} public final class BuildConfig { public static final int VERSION_CODE = 6; public static final String VERSION_NAME = "test"; public static final String GITEE_RELEASE_REPO = ""; public static final String UPDATE_INDEX_PATH = "/raw/updates/android.json"; }' |
        Set-Content -Encoding ascii -LiteralPath $buildConfig
    $src = Join-Path $PSScriptRoot '../java/org/pal4/port'
    $client = Join-Path $src 'AndroidUpdateClient.java'
    $restart = Join-Path $src 'AndroidUpdateRestart.java'
    $test = Join-Path $PSScriptRoot 'AndroidUpdateGiteeContract.java'
    $sources = @($buildConfig, $client, "$src/AndroidUpdateNotes.java", $restart, $test)
    if ($NativeLibraryDir) {
        $storage = Join-Path $PSScriptRoot '../../../../game/ports/android/app/src/main/java/org/pal4/port/GameDataDirectory.java'
        $sources += @("$src/LauncherFlow.java", $storage, "$src/UserDataPackage.java",
                      "$PSScriptRoot/LauncherNativeContract.java")
    }
    & $javac -encoding UTF-8 -cp $AndroidJar -d $scratch @sources
    if ($LASTEXITCODE) { throw 'Host Java compile failed' }
    & $java -cp ($scratch + [IO.Path]::PathSeparator + $AndroidJar) org.pal4.port.AndroidUpdateGiteeContract
    if ($LASTEXITCODE) { throw 'Gitee URL contract failed' }
    if ($NativeLibraryDir) {
        $cp = $scratch + [IO.Path]::PathSeparator + $AndroidJar
        & $java "-Djava.library.path=$NativeLibraryDir" -cp $cp org.pal4.port.AndroidUpdateGiteeContract --native
        if ($LASTEXITCODE) { throw 'Native update index contract failed' }
        $fixture = "$scratch/fixture.pal4data"
        $portable = (Resolve-Path "$PSScriptRoot/../../../../tools/portable").Path
        # Use the actual packager with synthetic content for all stock paths.
        & python -B -c @"
import sys
sys.path.insert(0,sys.argv[1])
from test_pal4_data_package import Smoke, build, UI_REQUIRED
from pal4_data_package import build_saves
case = Smoke()
case.setUp()
try:
    ui = case.base/'ui'
    for name in UI_REQUIRED:
        path = ui/name
        path.parent.mkdir(parents=True,exist_ok=True)
        path.write_bytes(b'ui')
    (case.data/'Music'/'青鸾峰.mp3').write_bytes(b'0'*300000)
    build(case.game,case.pack,True,ui_dir=ui)
    case.pack.rename(sys.argv[2])
    build_saves(case.game/'save',sys.argv[2]+'.pal4save')
finally:
    case.doCleanups()
"@ $portable $fixture
        if ($LASTEXITCODE) { throw 'Creating the installer fixture failed' }
        & $java "-Djava.library.path=$NativeLibraryDir" -cp $cp org.pal4.port.LauncherNativeContract "$scratch/PAL4" $fixture
        if ($LASTEXITCODE) { throw 'Native launcher contract failed' }
    }
} finally {
    $actual = (Resolve-Path -LiteralPath $scratch).Path
    $expectedParent = (Resolve-Path -LiteralPath ([IO.Path]::GetTempPath())).Path
    if ((Split-Path -Parent $actual) -eq $expectedParent -and (Split-Path -Leaf $actual) -match '^openpal4-gitee-test-[a-f0-9-]{36}$') {
        Remove-Item -LiteralPath $actual -Recurse -Force
    }
}
