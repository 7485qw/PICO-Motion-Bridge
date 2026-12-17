param(
    [string]$Destination = 'build/MotionBridgeNative',
    [string]$VcVars = 'C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat',
    [switch]$Verify
)
$ErrorActionPreference = 'Stop'
$workspace = Split-Path -Parent $PSScriptRoot
Push-Location -LiteralPath $workspace
try {
    $work = 'build/pc-native'
    $null = New-Item -ItemType Directory -Force -Path $work, $Destination
    $source = 'pc/MotionBridgeNative'
    $loadCompiler = 'call "' + $VcVars + '" >nul && '
    $options = '/nologo /std:c++20 /EHsc /O2 /GL /MT /W4 /utf-8 /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX'
    $storeLibraries = 'shell32.lib advapi32.lib ole32.lib uuid.lib iphlpapi.lib ws2_32.lib bcrypt.lib windowsapp.lib'
    $command = $loadCompiler +
        "rc /nologo /I $source /fo $work/app.res $source/app.rc && " +
        "cl $options /Fo$work/ $source/main.cpp $source/bridge_store.cpp $work/app.res " +
        "/link /SUBSYSTEM:WINDOWS /LTCG /OPT:REF /OPT:ICF /MANIFEST:NO /OUT:$work/MotionBridge.exe " +
        "gdi32.lib user32.lib comctl32.lib $storeLibraries"
    cmd.exe /d /c $command
    if ($LASTEXITCODE) { throw 'Native Motion Bridge build failed.' }
    if ($Verify) {
        $tests = Join-Path (Resolve-Path $work).Path ('verify-' + [Guid]::NewGuid().ToString('N').Substring(0,8))
        $ui = Join-Path $tests 'ui'
        $gui = Start-Process -FilePath "$work/MotionBridge.exe" -ArgumentList '--verify',('"' + $ui + '"') -PassThru -Wait
        if ($gui.ExitCode -ne 0 -or !(Test-Path -LiteralPath "$ui/verified.txt")) {
            if (Test-Path -LiteralPath "$ui/error.txt") { Get-Content -Encoding UTF8 -LiteralPath "$ui/error.txt" }
            throw "Native UI verification failed in $ui."
        }
        Get-Content -LiteralPath "$ui/verified.txt"
        cmd.exe /d /c ($loadCompiler +
            "cl $options /Fo$work/ tests/native_registration.cpp $work/bridge_store.obj " +
            "/link /LTCG /OUT:$work/native_registration.exe $storeLibraries")
        if ($LASTEXITCODE) { throw 'Native registration verification build failed.' }
        & "$work/native_registration.exe" (Join-Path $tests 'registration')
        if ($LASTEXITCODE) { throw "Native registration verification failed in $tests." }
    }
    Copy-Item -LiteralPath "$work/MotionBridge.exe" -Destination $Destination -Force
} finally {
    Pop-Location
}
