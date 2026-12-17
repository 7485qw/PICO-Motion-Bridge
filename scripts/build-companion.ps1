param(
    [string]$Address,
    [uint16]$Port,
    [string]$Ndk = '.tools/android-ndk-r28c',
    [string]$BuildTools = '.tools/android-15',
    [string]$AndroidJar = '.tools/sdk/android-35/android.jar',
    [string]$OpenXrAar = '.tools/khronos-openxr-1.1.53.aar',
    [string]$Destination = 'dist/MotionBridge-LAN',
    [string]$SigningDirectory = (Join-Path $env:LOCALAPPDATA 'PicoSteamLink'),
    [switch]$Verify,
    [string]$VcVars = 'C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat'
)
$ErrorActionPreference = 'Stop'
Set-Location (Split-Path -Parent $PSScriptRoot)
$dist = $Destination
$work = 'build/companion-lan-' + [Guid]::NewGuid().ToString('N').Substring(0,8)
$null = New-Item -ItemType Directory -Force "$work/lib", "$work/classes", "$work/generated", "$work/dex", "$work/assets", $dist

function Run([string]$Program, [string[]]$Arguments) {
    & $Program @Arguments
    if ($LASTEXITCODE) { throw "$Program failed with exit code $LASTEXITCODE" }
}

$preset = "$work/assets/bridge-default.txt"
if ($Address) {
    $ip = [Net.IPAddress]::Parse($Address)
    if ($ip.AddressFamily -ne 'InterNetwork' -or $ip.ToString() -ne $Address -or $ip.GetAddressBytes()[0] -in 0,127 -or
        $ip.GetAddressBytes()[0] -ge 224) { throw 'Enter a LAN IPv4 address.' }
    $endpoint = '{0}:{1}' -f $Address, $(if ($Port) { $Port } else { 47982 })
    [IO.File]::WriteAllText((Join-Path $PWD $preset), $endpoint, [Text.Encoding]::ASCII)
}

Run python @('-c', 'import pathlib,sys,zipfile; pathlib.Path(sys.argv[2]).write_bytes(zipfile.ZipFile(sys.argv[1]).read("jni/arm64-v8a/libopenxr_loader.so"))',
    $OpenXrAar, "$work/lib/libopenxr_loader.so")
$toolchain = Join-Path $Ndk 'toolchains/llvm/prebuilt/windows-x86_64'
$obj = Join-Path $toolchain 'bin/llvm-readelf.exe'
$requirements = (& $obj -d "$work/lib/libopenxr_loader.so") -join [Environment]::NewLine
if ($LASTEXITCODE) { throw 'OpenXR loader ELF could not be read.' }
if ($requirements -match 'libc\+\+_shared\.so') {
    Copy-Item (Join-Path $toolchain 'sysroot/usr/lib/aarch64-linux-android/libc++_shared.so') "$work/lib/"
}
$cc = Join-Path $toolchain 'bin/aarch64-linux-android29-clang++.cmd'
Run $cc @('-std=c++17','-O2','-Wall','-Wextra','-Werror','-fPIC','-static-libstdc++',
    '-fvisibility=hidden','-shared','-Wl,--exclude-libs,ALL','-Wl,--no-undefined','-Ithird_party',
    'src/companion.cpp',"-L$work/lib",'-lopenxr_loader','-lEGL','-llog','-o',"$work/lib/libmotion_bridge.so")

$aapt = Join-Path $BuildTools 'aapt2.exe'
Run $aapt @('compile','--dir','companion/res','-o',"$work/res.zip")
Run $aapt @('link','-I',$AndroidJar,'--manifest','companion/AndroidManifest.xml',
    '--java',"$work/generated",'-A',"$work/assets",'-o',"$work/resources.apk","$work/res.zip")
$sources = @(Get-ChildItem companion/java, "$work/generated" -Recurse -Filter '*.java' | ForEach-Object FullName)
Run javac (@('-encoding','UTF-8','--release','8','-Xlint:-options','-classpath',
    $AndroidJar,'-d',"$work/classes") + $sources)
Run jar @('cf',"$work/app.jar",'-C',"$work/classes",'.')
$d8 = Join-Path $BuildTools 'lib/d8.jar'
Run java @('-cp',$d8,'com.android.tools.r8.D8','--min-api','29','--lib',$AndroidJar,
    '--output',"$work/dex","$work/app.jar")
Run python @("$PSScriptRoot/package-companion.py",$work)
$zipalign = Join-Path $BuildTools 'zipalign.exe'
Run $zipalign @('-P','16','-f','4',"$work/unsigned.apk","$work/aligned.apk")

$signing = $SigningDirectory
$null = New-Item -ItemType Directory -Force -Path $signing
$keystore = Join-Path $signing 'motion-bridge.p12'
$password = Join-Path $signing 'motion-bridge.pass'
if (!(Test-Path -LiteralPath $keystore)) {
    if (!(Test-Path -LiteralPath $password)) {
        $secret = [Guid]::NewGuid().ToString('N') + [Guid]::NewGuid().ToString('N')
        [IO.File]::WriteAllText($password, $secret, [Text.Encoding]::ASCII)
    }
    Run keytool @('-genkeypair','-storetype','PKCS12','-keystore',$keystore,
        '-storepass:file',$password,'-alias','motion-bridge','-keyalg','RSA','-keysize','3072',
        '-validity','10000','-dname','CN=PICO Motion Bridge')
}
$signer = Join-Path $BuildTools 'lib/apksigner.jar'
Run java @('-jar',$signer,'sign','--ks',$keystore,'--ks-pass',"file:$password",
    '--v2-signing-enabled','true','--v3-signing-enabled','true','--v4-signing-enabled','false',
    '--out',"$work/signed.apk","$work/aligned.apk")
Run java @('-jar',$signer,'verify','--verbose',"$work/signed.apk")
Run $zipalign @('-c','-P','16','4',"$work/signed.apk")

$desktop = "$dist/Windows"
& "$PSScriptRoot/build-driver.ps1" -Destination "$desktop/driver" -VcVars $VcVars
& "$PSScriptRoot/build-pc.ps1" -Destination $desktop -VcVars $VcVars -Verify:$Verify
Copy-Item 'pc/使用说明.md', 'pc/USER_GUIDE.en.md' "$desktop/"
Copy-Item 'companion/使用说明.md', 'companion/USER_GUIDE.en.md' "$dist/"
Copy-Item third_party/LICENSE-OpenXR.txt "$dist/"
Copy-Item LICENSE, THIRD_PARTY_NOTICES.md "$dist/"
Copy-Item "$work/signed.apk" "$dist/PICO-Motion-Bridge.apk"
