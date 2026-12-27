# PICO Motion Bridge

[English](#english) · [简体中文](#简体中文)

## English

PICO Motion Bridge forwards PICO Motion Tracker poses to SteamVR while you stream through the **official Steam Link app**. The headset app captures poses and sends them over UDP. The Windows OpenVR driver aligns, filters, and submits them as generic SteamVR trackers. The native Win32 console requires no .NET runtime.

[Download the headset APK, Windows console, and SteamVR driver](https://github.com/7485qw/PICO-Motion-Bridge/releases/latest) · [Headset guide](companion/USER_GUIDE.en.md) · [Windows guide](pc/USER_GUIDE.en.md) · [Build from source](BUILDING.en.md)

### Quick start

1. Extract the full release to a permanent folder on Windows. Open `Windows/MotionBridge.exe`, select **Connection & driver**, register the driver, and start or restart SteamVR.
2. Install `PICO-Motion-Bridge.apk` on the headset. Pair and calibrate your trackers in PICO Motion Trackers.
3. Connect the headset and PC to the same trusted LAN. In the headset app, tap **Find a PC**, then select your computer by name. Forwarding starts from that selection.
4. Open the official Steam Link app and start streaming. Face forward and stay still for about two seconds. Check the waist and feet under **Manage Trackers** in SteamVR, then calibrate in your game.

The release includes Windows **1.4.0** and headset **1.1.0**. Update the headset app and SteamVR driver together for discovery. With the driver loaded, the PC stays discoverable even when the Windows console is closed. Both apps offer **Language / 语言** for English and Simplified Chinese. Available tracking points depend on the headset and tracker state.

Configure up to 14 body tracking points, filters, buffered interpolation, and short prediction in the Windows console. Object tracking mode can forward up to three visible objects. Discovery and pose forwarding use unauthenticated UDP on the local subnet, so use a trusted LAN.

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

1. 在 Windows 解压完整发布包到固定目录。打开 `Windows/MotionBridge.exe`，在「连接与驱动」注册驱动，然后启动或重启 SteamVR。
2. 在头显安装发布包中的 `PICO-Motion-Bridge.apk`。在 PICO 的「动作追踪器」里配对设备并校准。
3. 让电脑和头显连接同一个可信局域网。在头显 Bridge 点「发现电脑」，从列表选择电脑名称，即可连接并开始转发。
4. 切到官方 Steam Link 开始串流，戴着头显面朝前静止约两秒。随后在 SteamVR 的「管理追踪器」里检查腰部和双脚，并按游戏要求校准。

当前版本为 Windows **1.4.0** 和头显 **1.1.0**。请同时更新头显应用和 SteamVR 驱动。驱动加载后，即使关闭 Windows 控制台，头显也能发现电脑。两端均可在「Language / 语言」中切换英文或简体中文。有效追踪点由头显运行时和设备状态决定。

Windows 控制台可配置 14 个身体关节点、滤波、插值及短时预测。头显物体追踪模式可发送最多 3 个独立物体。自动发现和姿态转发使用没有身份认证的本地子网 UDP，请在可信局域网使用。

### 目录

| 路径 | 内容 |
| --- | --- |
| `companion/` | 头显应用与前台服务 |
| `src/` | OpenXR 采集、UDP 协议、坐标对齐、滤波和 SteamVR 驱动 |
| `pc/MotionBridgeNative/` | Win32 控制台 |
| `scripts/`、`tests/` | 构建、打包和测试 |

[MIT License](LICENSE) 适用于项目代码。依赖的授权及来源见 [Third-party notices](THIRD_PARTY_NOTICES.md)。
