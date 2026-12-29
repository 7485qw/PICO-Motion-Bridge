# PICO Motion Bridge 1.2.0 on the headset

[简体中文使用说明](使用说明.md)

The headset app forwards PICO Motion Tracker poses to the OpenVR driver on your PC. Steam Link handles the stream. The app follows the system language by default. Use **Language / 语言** on the main screen to choose English or Simplified Chinese.

## Install and connect

1. Extract the full release to a permanent folder on your Windows PC. Open `Windows/MotionBridge.exe` and register the driver under **Connection & driver** on first setup. Leave the console open.
2. Install `PICO-Motion-Bridge.apk` on your headset and open **PICO Motion Bridge** from your app library. Install the official Steam Link app separately. With the Windows 1.5.0 driver, version 1.2.0 automatically transmits OpenXR pose timestamps.
3. Put both devices on the same trusted LAN. The Windows **LAN discovery** panel shows the PC name to look for. You can select it with SteamVR closed.

## Start a VR session

1. In PICO Motion Trackers, select the tracking mode, pair the trackers, and calibrate.
2. In PICO Motion Bridge, tap **Find a PC** and select your computer. Allow PICO spatial data access if asked. If SteamVR is closed, the app shows **Connected to PC · Waiting for SteamVR**. **PC confirmed** appears once the driver acknowledges poses.
3. Open the official Steam Link app and start streaming. Face forward and stay still for about two seconds so the driver can align the poses.
4. In SteamVR **Settings → Controllers → Manage Trackers**, check the waist and feet. Confirm they follow your motion and finish calibration in the game.
5. When done, select **Disconnect** in the headset app or **Stop** in its notification. To switch computers, disconnect and run discovery again.

Choose **Filters → Everyday · Auto** on your PC to adjust foot lock and smoothing. See the [Windows guide](Windows/USER_GUIDE.en.md).

## Troubleshoot

| Symptom | What to check |
| --- | --- |
| No PC found | Open Motion Bridge on Windows and check its **LAN discovery** status. Guest Wi-Fi and client isolation can block discovery. If needed, allow inbound UDP 47983–47984 for `MotionBridge.exe` and `vrserver.exe` from the local subnet. |
| Waiting for PC after selecting it | Check Windows Firewall for the driver's pose port (UDP 47982 by default). Search again if the PC changed networks. |
| PC confirmed but no trackers in game | Check the headset's valid-pose counter, tracker calibration, tracking mode, and enabled roles in Windows. |
| Tracker rotation or position is off | Select **Realign SteamVR** in Windows, face forward, and hold still for two seconds. Recalibrate in the game if needed. |
| Object tracking | Select object tracking in PICO Motion Trackers and keep the trackers in camera view. The bridge supports up to three objects. |

Discovery and pose forwarding have no sender authentication. Use them on a trusted LAN.
