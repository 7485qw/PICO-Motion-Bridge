param(
    [Parameter(Mandatory)][string]$Source,
    [Parameter(Mandatory)][string]$Output
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path -LiteralPath $Source).Path
$archive = [IO.Path]::GetFullPath($Output)
if ([IO.Path]::GetRelativePath($root, $archive) -notmatch '^\.\.(?:[/\\]|$)' -or
    [IO.Path]::GetExtension($archive) -ine '.zip' -or (Test-Path -LiteralPath $archive)) {
    throw 'Choose a new ZIP path outside the source directory.'
}

$expected = @(
    'LICENSE', 'LICENSE-OpenXR.txt', 'THIRD_PARTY_NOTICES.md', '使用说明.md', 'USER_GUIDE.en.md', 'PICO-Motion-Bridge.apk',
    'Windows/MotionBridge.exe', 'Windows/使用说明.md', 'Windows/USER_GUIDE.en.md', 'Windows/driver/LICENSE-OpenVR.txt',
    'Windows/driver/driver.vrdrivermanifest', 'Windows/driver/bin/win64/driver_pico_steamlink.dll',
    'Windows/driver/resources/settings/default.vrsettings'
)
$actual = @(Get-ChildItem -File -Recurse -Force -LiteralPath $root | ForEach-Object {
    [IO.Path]::GetRelativePath($root, $_.FullName).Replace('\', '/')
} | Where-Object { $_ -ne 'SHA256SUMS.txt' })
if (Compare-Object $expected $actual -CaseSensitive) { throw 'Unexpected or missing files in the release directory.' }

$apk = [IO.Compression.ZipFile]::OpenRead((Join-Path $root 'PICO-Motion-Bridge.apk'))
try {
    if ($apk.GetEntry('assets/bridge-default.txt')) { throw 'The public APK contains a prefilled connection.' }
} finally {
    $apk.Dispose()
}

$hashes = [ordered]@{}
foreach ($name in $expected) { $hashes[$name] = (Get-FileHash -LiteralPath (Join-Path $root $name)).Hash.ToLowerInvariant() }
[IO.File]::WriteAllLines((Join-Path $root 'SHA256SUMS.txt'), [string[]]@(
    foreach ($name in $expected) { "$($hashes[$name])  $name" }
), [Text.UTF8Encoding]::new($false))

$parent = Split-Path -Parent $archive
$null = New-Item -ItemType Directory -Path $parent -Force
$temporary = Join-Path $parent ('.release-' + [Guid]::NewGuid().ToString('N') + '.zip')
try {
    [IO.Compression.ZipFile]::CreateFromDirectory($root, $temporary, [IO.Compression.CompressionLevel]::Optimal, $false)
    $verify = [IO.Compression.ZipFile]::OpenRead($temporary)
    try {
        $files = @($verify.Entries | Where-Object Name)
        if ($files.Count -ne ($expected.Count + 1)) { throw 'Release archive file count mismatch.' }
        foreach ($name in $expected + 'SHA256SUMS.txt') {
            $entry = $verify.GetEntry($name)
            if (!$entry) { throw "Missing release entry $name." }
            $stream = $entry.Open()
            try {
                $archivedHash = (Get-FileHash -InputStream $stream).Hash
                $expectedHash = if ($name -eq 'SHA256SUMS.txt') {
                    (Get-FileHash -LiteralPath (Join-Path $root $name)).Hash
                } else { $hashes[$name] }
                if ($archivedHash -ne $expectedHash) { throw "Release hash mismatch for $name." }
            } finally {
                $stream.Dispose()
            }
        }
    } finally {
        $verify.Dispose()
    }
    [IO.File]::Move($temporary, $archive)
    Get-FileHash -LiteralPath $archive
} finally {
    if (Test-Path -LiteralPath $temporary) { Remove-Item -LiteralPath $temporary }
}
