# Embedded by the VK launcher. Keep the package contract in sync with tools/ci/windows-vk.ps1.
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$zipPath = $env:OPENPAL4_UPDATE_ZIP
$player = 'pal4-windows-vulkan.exe'
$required = @(
    $player, 'SDL2.dll', 'SDL2_mixer.dll', 'libxmp.dll', 'LICENSE.xmp.txt',
    'atomic_basic.vert.spv', 'atomic_basic.frag.spv', 'combat_oldtv.frag.spv',
    'scene_invert.frag.spv', 'scene_blur.frag.spv', 'LICENSE.LGPL', 'LICENSE',
    'THIRD_PARTY_NOTICES.md', 'LICENSE.SDL2.txt', 'LICENSE.SDL2_mixer.txt', 'SHA256SUMS.txt'
)

function Assert-PlainPath([string]$Path) {
    while ($Path) {
        if ([IO.File]::GetAttributes($Path) -band [IO.FileAttributes]::ReparsePoint) {
            throw ('不允许使用重解析点：' + $Path)
        }
        $Path = [IO.Path]::GetDirectoryName($Path)
    }
}

function Test-ExistingFile([string]$Path) {
    try { $attrs = [IO.File]::GetAttributes($Path) }
    catch [IO.FileNotFoundException] { return $false }
    if ($attrs -band ([IO.FileAttributes]::Directory -bor [IO.FileAttributes]::ReparsePoint)) {
        throw ('不是普通文件：' + $Path)
    }
    return $true
}

function Expand-Package($Archive, $Stage) {
    $mpv = @('libmpv-2.dll', 'mpv-2.dll')
    $allowed = $required + $mpv
    $entries = @{}
    $remaining = 512MB
    foreach ($entry in $Archive.Entries) {
        $name = $entry.FullName
        $type = ($entry.ExternalAttributes -shr 16) -band 0xf000
        if ($name -cnotmatch '\A[A-Za-z0-9_.-]+\z' -or $name -notin $allowed -or
            $entries.ContainsKey($name) -or ($entry.ExternalAttributes -band 0x410) -or
            $type -notin @(0, 0x8000) -or $entry.Length -le 0 -or $entry.Length -gt $remaining) {
            throw ('更新包文件名、类型或大小异常：' + $name)
        }
        $remaining -= $entry.Length
        $entries[$name] = $entry
    }
    if ($entries.Count -ne ($required.Count + 1)) { throw '更新包文件数量不符。' }
    foreach ($name in $required) {
        if (!$entries.ContainsKey($name)) { throw ('更新包缺少文件：' + $name) }
    }

    # Limit actual output too: the uncompressed size in the central directory is untrusted.
    $buffer = [byte[]]::new(65536)
    foreach ($name in $allowed) {
        if (!$entries.ContainsKey($name)) { continue }
        $entry = $entries[$name]
        $source = $entry.Open()
        try {
            $dest = [IO.File]::Open([IO.Path]::Combine($Stage, $name), 'CreateNew', 'Write', 'None')
            try {
                $left = $entry.Length
                while (($n = $source.Read($buffer, 0, $buffer.Length)) -gt 0) {
                    $left -= $n
                    if ($left -lt 0) { throw ('解压超出预期长度：' + $name) }
                    $dest.Write($buffer, 0, $n)
                }
                if ($left -ne 0) { throw ('解压长度不符：' + $name) }
            } finally { $dest.Dispose() }
        } finally { $source.Dispose() }
        $name
    }
}

function Get-StagedFiles($Stage) {
    Assert-PlainPath $zipPath
    $stream = [IO.File]::Open($zipPath, 'Open', 'Read', 'Read')
    try {
        if ($stream.Length -le 0 -or $stream.Length -ne [long]$env:OPENPAL4_UPDATE_SIZE) {
            throw '更新包大小校验失败。'
        }
        $sha = [Security.Cryptography.SHA256]::Create()
        try { $hash = [BitConverter]::ToString($sha.ComputeHash($stream)).Replace('-', '') }
        finally { $sha.Dispose() }
        if ($hash -ne $env:OPENPAL4_UPDATE_SHA256) { throw '更新包 SHA-256 校验失败。' }
        $stream.Position = 0
        $archive = [IO.Compression.ZipArchive]::new($stream, 'Read', $true)
        try { Expand-Package $archive $Stage } finally { $archive.Dispose() }
    } finally { $stream.Dispose() }
}

# Check the actual executable and every native library, not just the archive
# name or manifest. Fail before moving anything into the installation.
function Assert-PeMachine([string]$Path, [int]$Machine) {
    $file = [IO.File]::Open($Path, 'Open', 'Read', 'Read')
    try {
        $reader = [IO.BinaryReader]::new($file)
        try {
            if ($file.Length -lt 64 -or $reader.ReadUInt16() -ne 0x5a4d) {
                throw ('不是有效的 Windows 程序或动态库：' + $Path)
            }
            $file.Position = 0x3c
            $offset = $reader.ReadUInt32()
            if ($offset -lt 64 -or [long]$offset + 6 -gt $file.Length) {
                throw ('Windows 程序头无效：' + $Path)
            }
            $file.Position = $offset
            if ($reader.ReadUInt32() -ne 0x00004550 -or $reader.ReadUInt16() -ne $Machine) {
                throw ('更新包架构不匹配：' + $Path)
            }
        } finally { $reader.Dispose() }
    } finally { $file.Dispose() }
}

function Start-UpdatedPlayer($Exe, $Root) {
    $info = [Diagnostics.ProcessStartInfo]::new($Exe)
    $info.WorkingDirectory = $Root
    $info.UseShellExecute = $false
    foreach ($key in @($info.EnvironmentVariables.Keys)) {
        if ($key -like 'OPENPAL4_UPDATE_*') { $info.EnvironmentVariables.Remove($key) }
    }
    $child = [Diagnostics.Process]::Start($info)
    $child.Dispose()
}

function Install-Package {
    $exe = [IO.Path]::GetFullPath($env:OPENPAL4_UPDATE_EXE)
    if ([IO.Path]::GetFileName($exe) -ne $player -or !(Test-ExistingFile $exe)) {
        throw ('无法识别当前程序：' + $exe)
    }
    Assert-PlainPath $exe
    $root = [IO.Path]::GetDirectoryName($exe)
    $parentId = [int]$env:OPENPAL4_UPDATE_PID
    if ($parentId -le 0 -or $parentId -eq $PID) { throw '启动器进程编号无效。' }
    try { $launcher = [Diagnostics.Process]::GetProcessById($parentId) }
    catch [ArgumentException] { $launcher = $null }
    if ($launcher) {
        try {
            if (!$launcher.WaitForExit(30000)) { throw '等待启动器退出超时。' }
        } finally { $launcher.Dispose() }
    }

    $stage = [IO.Path]::Combine($root, '.openpal4-update-' + [guid]::NewGuid().ToString('N'))
    $moves = [Collections.Stack]::new()
    $keep = $false
    [IO.Directory]::CreateDirectory($stage) | Out-Null
    try {
        Assert-PlainPath $stage
        $names = @(Get-StagedFiles $stage)
        $machine = switch ($env:OPENPAL4_UPDATE_ARCH) {
            'arm64' { 0xaa64 }
            'x64' { 0x8664 }
            default { throw '未知的启动器架构。' }
        }
        foreach ($name in $names) {
            if ($name -match '\.(exe|dll)$') {
                Assert-PeMachine ([IO.Path]::Combine($stage, $name)) $machine
            }
        }
        # Reversible same-volume renames. Never overwrite a file on a failed move.
        foreach ($name in $names) {
            $target = [IO.Path]::Combine($root, $name)
            if (Test-ExistingFile $target) {
                $backup = [IO.Path]::Combine($stage, $name + '.old')
                [IO.File]::Move($target, $backup)
                $moves.Push(@($backup, $target))
            }
            $new = [IO.Path]::Combine($stage, $name)
            [IO.File]::Move($new, $target)
            $moves.Push(@($target, $new))
        }
        Start-UpdatedPlayer $exe $root
    } catch {
        $reason = $_.Exception.Message
        while ($moves.Count) {
            $undo = $moves.Pop()
            try { [IO.File]::Move($undo[0], $undo[1]) }
            catch { $keep = $true }
        }
        if ($keep) { throw ($reason + [Environment]::NewLine + '回滚未完成，备份保留在：' + $stage) }
        throw
    } finally {
        if (!$keep) {
            try {
                Assert-PlainPath $stage
                foreach ($file in [IO.Directory]::GetFiles($stage)) { [IO.File]::Delete($file) }
                [IO.Directory]::Delete($stage)
            } catch { } # A cleanup failure must not undo a successful restart.
        }
    }
}

try {
    Add-Type -AssemblyName System.IO.Compression
    Install-Package
} catch {
    $message = $_.Exception.Message + [Environment]::NewLine + '下载文件保留在：' + $zipPath
    if ($env:OPENPAL4_UPDATE_TEST -eq '1') {
        [Console]::Error.WriteLine($message)
    } else {
        Add-Type -AssemblyName System.Windows.Forms
        [void][Windows.Forms.MessageBox]::Show($message, 'OpenPAL4 更新失败', 'OK', 'Error')
    }
    exit 1
}
exit 0
