# PICO Motion Bridge 1.0.5 on the headset

[简体中文使用说明](使用说明.md)

The headset app forwards PICO Motion Tracker poses to the OpenVR driver on your PC. Steam Link handles the stream. The app follows the system language by default. Use **Language / 语言** on the main screen to choose English or Simplified Chinese.

## Install and connect

1. Extract the full release to a permanent folder on your Windows PC. Open `Windows/MotionBridge.exe`, register the driver under **Connection & driver**, then start or restart SteamVR.
2. Install `PICO-Motion-Bridge.apk` on your headset and open **PICO Motion Bridge** from your app library. Install the official Steam Link app separately.
3. Put both devices on the same trusted LAN. In **Edit PC connection**, enter the PC's LAN IPv4 address and the port shown in the Windows console (default UDP `47982`). To edit the connection while forwarding, stop forwarding first. Saved IP and port values carry over on an in-place upgrade.

## Start a VR session

1. In PICO Motion Trackers, select the tracking mode, pair the trackers, and calibrate.
2. In PICO Motion Bridge, select **Start forwarding**. Allow PICO spatial data access if asked. **PC confirmed** means the Windows driver acknowledged a packet.
3. Open the official Steam Link app and start streaming. Face forward and stay still for about two seconds so the driver can align the poses.
4. In SteamVR **Settings → Controllers → Manage Trackers**, check the waist and feet. Confirm they follow your motion and finish calibration in the game.
5. When done, select **Stop forwarding** in the headset app or **Stop** in its notification.

## Troubleshoot

| Symptom | What to check |
| --- | --- |
| Waiting for PC | Verify the IP and UDP port, SteamVR driver registration, and the Windows firewall. If needed, allow inbound UDP for `vrserver.exe` from the local subnet. |
| PC confirmed but no trackers in game | Check the headset's valid-pose counter, tracker calibration, tracking mode, and enabled roles in Windows. |
| Tracker rotation or position is off | Select **Realign SteamVR** in Windows, face forward, and hold still for two seconds. Recalibrate in the game if needed. |
| Object tracking | Select object tracking in PICO Motion Trackers and keep the trackers in camera view. The bridge supports up to three objects. |

The IP-and-port protocol has no sender authentication. Use it on a trusted LAN.
