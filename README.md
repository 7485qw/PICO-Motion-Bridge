# PICO Motion Bridge

[English](#english) · [简体中文](#简体中文)

## English

PICO Motion Bridge forwards PICO Motion Tracker poses to SteamVR while you stream through the **official Steam Link app**. The headset app captures poses and sends them over UDP. The Windows OpenVR driver aligns, filters, and submits them as generic SteamVR trackers. The native Win32 console requires no .NET runtime.

[Download the headset APK, Windows console, and SteamVR driver](https://github.com/7485qw/PICO-Motion-Bridge/releases/latest) · [Headset guide](companion/USER_GUIDE.en.md) · [Windows guide](pc/USER_GUIDE.en.md) · [Build from source](BUILDING.en.md)

### Quick start

1. Extract the full release to a permanent folder on Windows. Open `Windows/MotionBridge.exe` and keep it open. On first setup, register the driver under **Connection & driver**.
2. Install `PICO-Motion-Bridge.apk` on the headset. Pair and calibrate your trackers in PICO Motion Trackers.
3. Connect the headset and PC to the same trusted LAN. In the headset app, tap **Find a PC**, then select your computer by name. The headset can connect while SteamVR is closed.
4. Open the official Steam Link app and start streaming. Face forward and stay still for about two seconds. Check the waist and feet under **Manage Trackers** in SteamVR, then calibrate in your game.

The release includes Windows **1.5.0** and headset **1.2.0**. Once SteamVR loads the driver, it receives poses automatically and the Windows console can close. Both apps offer **Language / 语言** for English and Simplified Chinese. Available tracking points depend on the headset and tracker state.

Under **Filters**, choose **Everyday · Auto** for adaptive timing and 80% foot lock, **Dance** for quick steps, or **Standing** for stronger contact. Compare raw and processed motion on the live graph. Windows supports up to 14 body tracking points. Object tracking mode can forward up to three visible objects. Discovery and pose forwarding use unauthenticated UDP on the local subnet, so use a trusted LAN.

### Source layout

| Path | Contents |
| --- | --- |
| `companion/` | Headset app and Android foreground service |
| `src/` | OpenXR capture, UDP protocol, pose alignment, filters, and SteamVR driver |
| `pc/MotionBridgeNative/` | Win32 console |
| `scripts/`, `tests/` | Build, packaging, and tests |

Project code is available under the [MIT License](LICENSE). See the [third-party notices](THIRD_PARTY_NOTICES.md) for dependency licenses and attribution.

## 简体中文

用 **官方 Steam Link** 串流 SteamVR 时，将 PICO 动作追踪器转发为 SteamVR 通用追踪器。头显端采集姿态，Windows 上的 OpenVR 驱动接收 UDP 数据、对齐坐标、滤波并提交姿态。控制台采用原生 C++ / Win32，无需 .NET。

[下载 APK、Windows 控制台和 SteamVR 驱动](https://github.com/7485qw/PICO-Motion-Bridge/releases/latest) · [头显使用说明](companion/使用说明.md) · [Windows 使用说明](pc/使用说明.md) · [从源码构建](BUILDING.md)

### 快速开始

1. 在 Windows 解压完整发布包到固定目录，打开 `Windows/MotionBridge.exe` 并保持运行。首次安装时在「连接与驱动」注册驱动。
2. 在头显安装发布包中的 `PICO-Motion-Bridge.apk`。在 PICO 的「动作追踪器」里配对设备并校准。
3. 让电脑和头显连接同一个可信局域网。在头显 Bridge 点「发现电脑」，从列表选择电脑名称。SteamVR 尚未启动时也可以先连接。
4. 切到官方 Steam Link 开始串流，戴着头显面朝前静止约两秒。随后在 SteamVR 的「管理追踪器」里检查腰部和双脚，并按游戏要求校准。

当前版本为 Windows **1.5.0** 和头显 **1.2.0**。SteamVR 加载驱动后会自动接收姿态，此时可以关闭 Windows 控制台。两端均可在「Language / 语言」中切换英文或简体中文。有效追踪点由头显运行时和设备状态决定。

在「滤波与插帧」里选「日常 · 智能跟随」即可启用智能插帧与 80% 锁脚。快节奏舞蹈可选「跳舞 · 快速跟脚」，站稳仍有滑移时选「站立 · 强力锁脚」。实时曲线可对比原始和处理后的动作。Windows 支持配置 14 个身体关节点。头显物体追踪模式可发送最多 3 个独立物体。自动发现和姿态转发使用没有身份认证的本地子网 UDP，请在可信局域网使用。

### 目录

| 路径 | 内容 |
| --- | --- |
| `companion/` | 头显应用与前台服务 |
| `src/` | OpenXR 采集、UDP 协议、坐标对齐、滤波和 SteamVR 驱动 |
| `pc/MotionBridgeNative/` | Win32 控制台 |
| `scripts/`、`tests/` | 构建、打包和测试 |

[MIT License](LICENSE) 适用于项目代码。依赖的授权及来源见 [Third-party notices](THIRD_PARTY_NOTICES.md)。
