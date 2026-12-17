# Build from source

[简体中文构建说明](BUILDING.md)

Use Windows x64, PowerShell 7, Visual Studio 2022 with the C++ workload, and a Windows SDK. To build the headset app, also install a JDK (17 or 21 is recommended), Python 3, Android SDK `platforms;android-35`, `build-tools;35.0.0`, and `ndk;28.2.13676358` (r28c).

## Windows console and driver

```powershell
pwsh -File scripts/build-pc.ps1 -Verify
pwsh -File scripts/build-driver.ps1 -Destination dist/Windows/driver
```

The console is built at `build/MotionBridgeNative/MotionBridge.exe`. The `-Verify` option runs the bilingual DPI, settings migration, and simulated driver registration checks on an interactive Windows desktop. If needed, pass `-VcVars` with the path to your Visual Studio `vcvars64.bat`.

## Full release bundle

Run this from the repository root. Set `$sdk` to your Android SDK directory.

```powershell
$sdk = "$env:LOCALAPPDATA/Android/Sdk"
$null = New-Item -ItemType Directory -Force .tools
$aar = '.tools/khronos-openxr-1.1.53.aar'
Invoke-WebRequest 'https://repo.maven.apache.org/maven2/org/khronos/openxr/openxr_loader_for_android/1.1.53/openxr_loader_for_android-1.1.53.aar' -OutFile $aar
if ((Get-FileHash -LiteralPath $aar).Hash -ne '8495A9CB5F792D53EFFBEE25825557227DEE2192F15455FBD2214037D0D3B97C') {
    throw 'OpenXR loader SHA-256 mismatch.'
}
$options = @{
    Ndk = "$sdk/ndk/28.2.13676358"
    BuildTools = "$sdk/build-tools/35.0.0"
    AndroidJar = "$sdk/platforms/android-35/android.jar"
    OpenXrAar = $aar
    Verify = $true
}
./scripts/build-companion.ps1 @options
./scripts/package-release.ps1 -Source dist/MotionBridge-LAN -Output dist/PICO-Motion-Bridge-v1.3.1.zip
```

By default the script uses the APK signing files in `%LOCALAPPDATA%/PicoSteamLink`, generating a local key if necessary. Pass `-SigningDirectory` to keep a separate development key. Android only accepts an in-place upgrade signed with the same certificate, so retain the keystore and its password.

The default build leaves the desktop endpoint blank. Use `-Address` and `-Port` only for a local build with a prefilled endpoint.
