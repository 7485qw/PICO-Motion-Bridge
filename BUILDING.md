# 从源码构建

[English build instructions](BUILDING.en.md)

用 Windows x64、PowerShell 7、Visual Studio 2022 C++ 工具链和 Windows SDK 构建。头显端另外需要 JDK（建议 17 或 21）、Python 3、Android SDK `platforms;android-35`、`build-tools;35.0.0`、`ndk;28.2.13676358`（r28c）。

## Windows 控制台和驱动

```powershell
pwsh -File scripts/build-pc.ps1 -Verify
pwsh -File scripts/build-driver.ps1 -Destination dist/Windows/driver
```

控制台输出到 `build/MotionBridgeNative/MotionBridge.exe`。`-Verify` 在交互桌面上运行 DPI、配置迁移和模拟驱动注册测试。可用 `-VcVars` 指定自定义的 `vcvars64.bat`。

## 构建完整包

在仓库根目录执行以下命令。把 `$sdk` 改成自己的 Android SDK 路径。OpenXR loader 版本固定为 1.1.53。

```powershell
$sdk = "$env:LOCALAPPDATA/Android/Sdk"
$null = New-Item -ItemType Directory -Force .tools
$aar = '.tools/khronos-openxr-1.1.53.aar'
Invoke-WebRequest 'https://repo.maven.apache.org/maven2/org/khronos/openxr/openxr_loader_for_android/1.1.53/openxr_loader_for_android-1.1.53.aar' -OutFile $aar
if ((Get-FileHash -LiteralPath $aar).Hash -ne '8495A9CB5F792D53EFFBEE25825557227DEE2192F15455FBD2214037D0D3B97C') {
    throw 'OpenXR loader SHA-256 mismatch.'
}
./scripts/build-companion.ps1 -Ndk "$sdk/ndk/28.2.13676358" `
  -BuildTools "$sdk/build-tools/35.0.0" -AndroidJar "$sdk/platforms/android-35/android.jar" `
  -OpenXrAar $aar -Verify
./scripts/package-release.ps1 -Source dist/MotionBridge-LAN -Output dist/PICO-Motion-Bridge-v1.3.1.zip
```

构建脚本会使用 `%LOCALAPPDATA%/PicoSteamLink` 下现有的 APK 签名，或在首次构建时生成本地签名。可用 `-SigningDirectory` 为开发指定单独的目录。Android 覆盖安装要求两次构建使用相同的签名。保留签名密钥库和口令文件供以后升级。

默认生成通用 APK。仅在构建本地专用包时使用 `-Address` 和 `-Port` 预填地址和端口。
