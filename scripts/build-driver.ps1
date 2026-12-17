param(
    [Parameter(Mandatory)][string]$Destination,
    [string]$VcVars = 'C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat'
)
$ErrorActionPreference = 'Stop'
Set-Location (Split-Path -Parent $PSScriptRoot)
$null = New-Item -ItemType Directory -Force build, "$Destination/bin/win64", "$Destination/resources/settings"
$command = 'call "' + $VcVars + '" >nul && cl /nologo /std:c++17 /EHsc /O2 /MT /LD /W4 /external:Ithird_party /external:W0 /Fobuild/driver.obj src/driver.cpp /link /OUT:build/driver_pico_steamlink.dll /IMPLIB:build/driver_pico_steamlink.lib Ws2_32.lib Iphlpapi.lib'
cmd.exe /d /c $command
if ($LASTEXITCODE) { throw 'SteamVR driver build failed.' }
Copy-Item build/driver_pico_steamlink.dll "$Destination/bin/win64/"
Copy-Item third_party/LICENSE-OpenVR.txt "$Destination/"
@{
    name = 'pico_steamlink'
    directory = ''
    alwaysActivate = $true
    resourceOnly = $false
    showEnableInSettings = $true
} | ConvertTo-Json | Set-Content -Encoding Ascii "$Destination/driver.vrdrivermanifest"
$roleDefaults = @{}
Get-Content src/protocol.hpp | Select-String '\{"([^"]+)",\s*"([^"]+)",\s*\d+\}' -AllMatches |
    ForEach-Object {
        foreach ($m in $_.Matches) {
            $roleDefaults["/devices/pico_steamlink/PICO-STL-$($m.Groups[1].Value)"] = "TrackerRole_$($m.Groups[2].Value)"
        }
    }
@{
    driver_pico_steamlink = @{ enable = $true }
    trackers = $roleDefaults
} | ConvertTo-Json -Depth 3 | Set-Content -Encoding Ascii "$Destination/resources/settings/default.vrsettings"
