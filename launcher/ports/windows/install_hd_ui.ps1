$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$zipPath = $env:OPENPAL4_UI_ZIP
$target = [IO.Path]::GetFullPath($env:OPENPAL4_UI_TARGET)
$required = @('manifest.json', 'pal4.rcss', 'catalog.txt', 'sprites.txt', 'sequences.txt',
    'font-metrics.txt', 'layouts/MainWindow.rml')

function Assert-PlainPath([string]$Path) {
    while ($Path) {
        if ([IO.File]::Exists($Path) -or [IO.Directory]::Exists($Path)) {
            if ([IO.File]::GetAttributes($Path) -band [IO.FileAttributes]::ReparsePoint) {
                throw ('不允许使用重解析点：' + $Path)
            }
        }
        $next = [IO.Path]::GetDirectoryName($Path)
        if (!$next -or $next -eq $Path) { break }
        $Path = $next
    }
}

function Install-Package {
    if ([IO.Directory]::Exists($target) -or [IO.File]::Exists($target)) { throw '高清界面版本目录已存在。' }
    $parent = [IO.Path]::GetDirectoryName($target)
    if (!$parent) { throw '高清界面目标目录无效。' }
    [IO.Directory]::CreateDirectory($parent) | Out-Null
    Assert-PlainPath $parent
    Assert-PlainPath $zipPath

    $stream = [IO.File]::Open($zipPath, 'Open', 'Read', 'Read')
    $stage = [IO.Path]::Combine($parent, '.openpal4-hd-ui-' + [guid]::NewGuid().ToString('N'))
    $published = $false
    try {
        if ($stream.Length -le 0 -or $stream.Length -ne [long]$env:OPENPAL4_UI_SIZE) { throw '界面包大小校验失败。' }
        $sha = [Security.Cryptography.SHA256]::Create()
        try { $hash = [BitConverter]::ToString($sha.ComputeHash($stream)).Replace('-', '').ToLowerInvariant() }
        finally { $sha.Dispose() }
        if ($hash -ne $env:OPENPAL4_UI_SHA256) { throw '界面包 SHA-256 校验失败。' }
        $stream.Position = 0
        [IO.Directory]::CreateDirectory($stage) | Out-Null
        $archive = [IO.Compression.ZipArchive]::new($stream, 'Read', $true)
        try {
            $seen = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
            $found = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
            $remaining = 512MB
            foreach ($entry in $archive.Entries) {
                $name = $entry.FullName.Replace('\', '/')
                $directory = $name.EndsWith('/')
                $trimmed = $name.TrimEnd('/')
                if (!$trimmed -or $trimmed.StartsWith('/') -or $trimmed -match '(^|/)(\.|\.\.)(/|$)' -or
                    $trimmed -match '^[A-Za-z]:' -or $trimmed -match '[<>:"|?*\x00-\x1f]' -or
                    !$seen.Add($trimmed)) { throw ('界面包路径重复或不安全：' + $name) }
                $type = ($entry.ExternalAttributes -shr 16) -band 0xf000
                if (($entry.ExternalAttributes -band 0x410) -or $type -notin @(0, 0x4000, 0x8000)) {
                    throw ('界面包包含不支持的文件类型：' + $name)
                }
                $outPath = [IO.Path]::GetFullPath([IO.Path]::Combine($stage, $trimmed.Replace('/', [IO.Path]::DirectorySeparatorChar)))
                if (!$outPath.StartsWith($stage + [IO.Path]::DirectorySeparatorChar, [StringComparison]::OrdinalIgnoreCase)) {
                    throw ('界面包路径越界：' + $name)
                }
                if ($directory) { [IO.Directory]::CreateDirectory($outPath) | Out-Null; continue }
                if ($entry.Length -le 0 -or $entry.Length -gt $remaining) { throw ('界面包文件大小异常：' + $name) }
                $remaining -= $entry.Length
                $outParent = [IO.Path]::GetDirectoryName($outPath)
                [IO.Directory]::CreateDirectory($outParent) | Out-Null
                $source = $entry.Open()
                try {
                    $dest = [IO.File]::Open($outPath, 'CreateNew', 'Write', 'None')
                    try {
                        $buffer = [byte[]]::new(65536); $left = $entry.Length
                        while (($n = $source.Read($buffer, 0, $buffer.Length)) -gt 0) {
                            $left -= $n
                            if ($left -lt 0) { throw ('界面包解压超长：' + $name) }
                            $dest.Write($buffer, 0, $n)
                        }
                        if ($left -ne 0) { throw ('界面包解压长度不符：' + $name) }
                    } finally { $dest.Dispose() }
                } finally { $source.Dispose() }
                [void]$found.Add($trimmed)
            }
            foreach ($marker in $required) { if (!$found.Contains($marker)) { throw ('界面包缺少文件：' + $marker) } }
        } finally { $archive.Dispose() }
        Assert-PlainPath $stage
        [IO.Directory]::Move($stage, $target)
        $published = $true
    } finally {
        $stream.Dispose()
        if (!$published -and [IO.Directory]::Exists($stage)) {
            Assert-PlainPath $stage
            [IO.Directory]::Delete($stage, $true)
        }
    }
}

try {
    Add-Type -AssemblyName System.IO.Compression
    Install-Package
} catch {
    [Console]::Error.WriteLine($_.Exception.Message)
    exit 1
}
exit 0
