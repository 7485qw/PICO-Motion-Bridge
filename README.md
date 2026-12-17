# PICO Motion Bridge

用 **官方 Steam Link** 串流 SteamVR 时，将 PICO 动作追踪器转发为 SteamVR 通用追踪器。头显端采集姿态，Windows 上的 OpenVR 驱动接收 UDP 数据、对齐坐标、滤波并提交姿态。控制台采用原生 C++ / Win32，无需 .NET。

[下载 APK、Windows 控制台和 SteamVR 驱动](https://github.com/7485qw/PICO-Motion-Bridge/releases) · [头显使用说明](companion/使用说明.md) · [Windows 使用说明](pc/使用说明.md) · [从源码构建](BUILDING.md)

## 快速开始

1. 在 Windows 解压完整发布包到固定目录。打开 `Windows/MotionBridge.exe`，在「连接与驱动」注册驱动，然后启动或重启 SteamVR。
2. 在头显安装发布包中的 `PICO-Motion-Bridge.apk`。在 PICO 的「动作追踪器」里配对设备并校准。
3. 让电脑和头显连接同一个可信局域网。在头显 Bridge 的「修改电脑连接」里输入电脑 IPv4，以及控制台显示的 UDP 端口（默认 `47982`）。点「开始转发」。
4. 切到官方 Steam Link 开始串流，戴着头显面朝前静止约两秒。随后在 SteamVR 的「管理追踪器」里检查腰部和双脚，并按游戏要求校准。

当前版本为 Windows **1.3.0** 和头显 **1.0.4**。两端要一起更新。既有的局域网实机测试使用 PICO 4 Pro，配合 PICO OS 5.13.7。有效追踪点由头显运行时和设备状态决定。默认发布包无本机预填地址，新装时请填写自己的电脑 IP。

Windows 控制台可配置 14 个身体关节点、滤波、插值及短时预测。头显物体追踪模式可发送最多 3 个独立物体。设置保存后可关闭控制台。IP 和端口模式下的 UDP 数据没有身份认证，请在可信局域网使用。

## 目录

| 路径 | 内容 |
| --- | --- |
| `companion/` | 头显应用与前台服务 |
| `src/` | OpenXR 采集、UDP 协议、坐标对齐、滤波和 SteamVR 驱动 |
| `pc/MotionBridgeNative/` | Win32 控制台 |
| `scripts/`、`tests/` | 构建、打包和测试 |

## English

PICO Motion Bridge forwards motion tracker poses from a PICO headset to SteamVR while streaming through the official Steam Link app. Install the headset APK and register the accompanying Windows driver. Enter your PC's LAN IPv4 address and UDP port on the headset, start forwarding, and open Steam Link. Start with the waist and feet roles in SteamVR's tracker settings.

## 许可

[MIT License](LICENSE) 适用于项目代码。依赖的授权及来源见 [Third-party notices](THIRD_PARTY_NOTICES.md)。
