# PICO Motion Bridge · Windows 1.4.0

[简体中文使用说明](使用说明.md)

The Windows x64 bundle includes a native Win32 console and a SteamVR driver. Run `MotionBridge.exe` after extracting the bundle. It follows the system language by default. Open **Language / 语言** in the menu bar to select English or Simplified Chinese.

## Setup

1. In the Windows console, open **Connection & driver**, then select **Register driver**. Start or restart SteamVR. Register again if you move the driver folder. To remove it, select **Remove driver** and restart SteamVR.
2. Check the PC name and discoverability under **LAN discovery**. On the headset, tap **Find a PC** and select that name. The driver advertises the pose endpoint automatically.
3. Open official Steam Link and stream to the PC. Face forward and hold still for two seconds to align the tracking spaces.
4. In **Trackers**, choose the SteamVR tracking points. The default is waist and both feet. Use SteamVR's **Manage Trackers** screen to assign game roles.

The console can be closed during discovery or streaming while SteamVR is running. The driver reads saved settings from `%LOCALAPPDATA%/PicoSteamLink`. In a narrow window, settings stack vertically. Scroll or use Tab to reach lower controls. Numeric edits are saved when you press Enter or leave the field.

## Filters and output

Use **Filters → Preset** for a starting point. Position and rotation filters can also be set separately. The **Filter guide** explains each algorithm.

| Goal | Preset |
| --- | --- |
| Quick movement with low delay | **Low latency** uses adaptive filtering and direct output. |
| Moderate smoothing for everyday use | **Balanced** uses One Euro with a lower cutoff. |
| Reduce jitter in slow poses | **Stability first** uses Butterworth low-pass filtering. |
| Smooth otherwise stepped movement | **Smooth motion** starts at 24 ms of buffered interpolation. |
| Stable input and less delay | **Responsive interpolation** uses an 18 ms buffer. |
| Irregular or slower input | **Low-rate interpolation** uses a 38 ms buffer. |
| Extrapolate briefly between packets | **Short prediction** starts with an 8 ms prediction limit. |
| Compare with the raw input | **Off** disables filtering, interpolation, prediction, and spike rejection. |

Buffered interpolation blends received position and rotation samples. Short prediction extrapolates briefly using recent velocity and can overshoot when you stop suddenly. The game and video stream determine rendered frame rate. The **SteamVR updates/s** counter measures pose submissions.
