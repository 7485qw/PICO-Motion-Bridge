# PICO Motion Bridge · Windows 1.5.0

[简体中文使用说明](使用说明.md)

## Getting started

1. Exit SteamVR and extract the full bundle to a permanent directory. Run `Windows/MotionBridge.exe`. Choose **Connection & driver → Register driver** on first use or after moving the folder. When upgrading in place, replace the console and the entire driver folder together.
2. Leave the console open. On the same LAN, tap **Find a PC** in the headset app and select this PC. You can connect before launching SteamVR. Then start the official Steam Link stream.
3. Face forward and hold still for about two seconds. Wait for **Body tracking active**. Assign roles under **Manage Trackers** in SteamVR and calibrate in your game. The default is waist and two feet. The driver supports up to 14 body points and up to three objects in object mode.
4. Choose **Filters → Everyday · Auto**. Changes apply automatically. Once SteamVR has loaded the driver you can close the console. Use **Language / 语言** to switch languages.

Windows 1.5.0 works with headset 1.1.1 using estimated packet cadence. Install headset 1.2.0 over the previous app for OpenXR timestamps. The console reads the existing `filters.txt` and writes changes to `filters-v2.txt` under `%LOCALAPPDATA%/PicoSteamLink`. The port and tracking roles stay in `lan-settings.txt`. If your old preset is selected, choose a new one to try the new engine.

## Start with a preset

| Goal | Preset | Smoothing | Foot lock | Behavior |
| --- | --- | ---: | ---: | --- |
| Everyday full-body tracking | Everyday · Auto | 55 | 80 | Balances smoothing and response with automatic timing. |
| Kicks, turns and fast steps | Dance · Quick steps | 28 | 38 | Faster response and a lighter hold. Sudden stops can briefly overshoot. |
| Severe sliding when standing | Standing · Firm lock | 86 | 100 | Holds the planted support point horizontally. Deliberate slow slides may feel sticky. |
| Recording continuous motion | Record · Smooth arcs | 65 | 80 | Uses 34 ms of buffering and smooth curves without extrapolation. |
| Uneven arrivals | Unstable Wi-Fi | 54 | 80 | Allows up to 48 ms of adaptive buffering and up to 4 ms of prediction. |
| Check raw motion | Off | — | 0 | Bypasses filtering, spike rejection, foot lock, interpolation and prediction. |

**Smoothing** controls the adaptive filter. Increase it to suppress idle jitter, or lower it for a quicker start. At zero, interpolation and foot lock still work independently. Use **Advanced settings** to tune other filters.

**Foot lock** controls how much horizontal drift is removed while planted. Zero disables it, 80 cancels about four fifths and 100 pins the support point. Each foot is evaluated independently. The driver uses available foot and ankle points to infer contact, transfer weight along the foot and detect lift, pivots and sustained travel. The foot and ankle get the same horizontal correction. Height and rotation continue to follow the filtered motion. You can use the foot points alone. Missing tracking and realignment clear stale anchors.

**Check it in a minute.** Stand still for two seconds, shift your weight and lift one foot at a time. Check that the planted side stays locked while the raised side becomes free. Try 90–100 for strong drift, or 0–40 for sliding dance steps. When both feet are elevated, realign while standing or disable foot lock. Contact is inferred from motion, without pressure sensors.

## Compare motion

- Select **Compare raw** to test raw output in SteamVR. Select **Restore effects** or close the console to return to the saved settings.
- Orange is incoming position and green is the processed output, both in headset coordinates. Select waist or either foot and a direction. The graph spans approximately 2.5 seconds, with the low end of the visible range at zero. Each number is its peak-to-peak excursion. Choose height to inspect lift or a horizontal axis to inspect drift.
- Before streaming, the demo runs simulated 35 Hz drift and stepping through the same filters. The live graph appears when tracked waist or foot samples arrive.
- Headset packets/s counts incoming packets. SteamVR updates/s counts pose submissions, including held poses. The application and display determine rendered frame rate. Frequent holds during continuous motion can indicate a short buffer. Try **Unstable Wi-Fi** or increase the maximum buffer. Holds are normal while standing still.
- **Buffer** shows the current look-back time. **Jitter** reflects variations in arrival spacing. The four percentages describe how recent tracker updates were computed. These metrics cover part of the motion pipeline.

## Advanced settings

The driver targets 180 updates/s on an independent clock. Choose 90, 120, 144, 180 or 240 Hz. Higher rates give SteamVR more recent poses to sample. Actual timing depends on scheduling. The receiver processes packets in sequence and recognizes regular runs of repeated body samples.

| Output mode | Behavior |
| --- | --- |
| Adaptive timing | Varies the buffer with input cadence, repeated frames and arrival jitter. Interpolates between received samples, then extrapolates briefly when necessary. Reduces prediction on braking or reversal. Buffer and prediction limits are independent. |
| Smooth curve | Uses shape-preserving cubic Hermite interpolation per position axis. Rotation follows the shortest quaternion arc. Try 30–35 ms at 35 Hz and 16–20 ms at 72 Hz. |
| Buffered interpolation | Linear position and spherical rotation interpolation with a fixed 0–55 ms buffer. Shorter buffers can hold some frames. |
| Short prediction | Uses recent velocity up to the selected limit of 0–24 ms. Predictions are capped at 3.5 cm of travel and about 8° of rotation. Can overshoot sudden stops. |
| Direct output | Sends the latest filtered pose without an interpolation buffer. |

Choose position and rotation filters independently. Older presets remain available. Press Enter or leave the field to save numeric edits. Narrow windows use a single scrollable column with keyboard navigation.

| Filter | Use and trade-off |
| --- | --- |
| Adaptive stabilization | Smooths small deviations while preserving coherent velocity, starts and reversals. Use the smoothing slider. |
| Damped spring | Softens starts and stops. Lower the frequency for gentler motion. |
| Raw | Passes this component through. Timing and foot contact remain independent. |
| EMA | Lightweight first-order filter. Lower cutoffs reduce jitter and increase lag. |
| One Euro | Raises the cutoff with speed. Increasing β reduces smoothing in fast motion. |
| Butterworth | Strong high-frequency attenuation. May rebound after a reversal. |
| Moving average, weighted average | Smooth the last 3, 5 or 7 samples. The weighted version favors recent samples. Larger windows increase lag. |
| Median | Rejects isolated spikes but may produce steps in continuous motion. |
| Savitzky–Golay | Endpoint fit over 5 or 7 timestamps. Preserves slope with modest noise reduction. |
| Alpha–beta, Kalman | Estimate velocity and position. Useful for continuous movement, with possible overshoot at stops. Hz adjusts response. |

## Reproducible replay

`tests/motion_replay.cpp` uses a 1.2 Hz, 22 cm amplitude sinusoid with periodic noise, arrival jitter and intermittent packet loss. The replay samples at 90 Hz for 10 seconds after 2 seconds of warm-up. Phase lag includes simulated transit. Still jitter is horizontal RMS about the mean foot position. Headset acquisition, SteamVR, game and display latency require hardware measurements.

| Input | Preset | Still jitter | Phase lag |
| --- | --- | ---: | ---: |
| 35 Hz | Original 18 ms responsive interpolation | 1.66 mm | 33.61 ms |
| 35 Hz | Everyday · Auto | 0.10 mm | 29.22 ms |
| 35 Hz | Dance · Quick steps | 0.87 mm | 20.28 ms |
| 72 Hz | Original 18 ms responsive interpolation | 1.88 mm | 31.61 ms |
| 72 Hz | Everyday · Auto | 0.12 mm | 23.26 ms |
| 72 Hz | Dance · Quick steps | 0.86 mm | 18.00 ms |

`tests/foot_lock.cpp` isolates contact correction. In a simulated planted stance with 40 mm of horizontal drift over two seconds, strengths 0, 60, 80 and 100 left 40, 16, 8 and 0 mm of travel respectively. Lifts and deliberate steps release the anchor.

References include [One Euro](https://gery.casiez.net/1euro/), [shape-preserving cubic interpolation](https://docs.scipy.org/doc/scipy/reference/generated/scipy.interpolate.PchipInterpolator.html), [RFC 3550 arrival jitter](https://www.rfc-editor.org/rfc/rfc3550.html#section-6.4.1), [FlowHMR-Windows contact anchoring and transitions](https://github.com/xiaoerofficial021-collab/FlowHMR-Windows/blob/bbaa95cd8c9d88aa6b7f96fb541cd702a4bee652/third_party/RGBMocapCorrection/rgbmocap_correction/contact_trajectory.py) and [Valve OpenVR driver documentation](https://github.com/ValveSoftware/openvr/blob/master/docs/Driver_API_Documentation.md).
