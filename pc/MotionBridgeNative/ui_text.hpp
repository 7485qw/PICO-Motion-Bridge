#pragma once

#include "bridge_store.hpp"
#include "localization.hpp"

#include <array>

namespace bridge {
using pico::FilterKind;
using pico::FilterSettings;
using pico::Resample;

constexpr std::array<UiText, pico::roleCount> roleNames{{
    {L"Waist", L"腰部"}, {L"Left foot", L"左脚"}, {L"Right foot", L"右脚"}, {L"Left knee", L"左膝"},
    {L"Right knee", L"右膝"}, {L"Left elbow", L"左肘"}, {L"Right elbow", L"右肘"}, {L"Chest", L"胸部"},
    {L"Left ankle", L"左踝"}, {L"Right ankle", L"右踝"}, {L"Left shoulder", L"左肩"}, {L"Right shoulder", L"右肩"},
    {L"Left wrist", L"左腕"}, {L"Right wrist", L"右腕"},
}};

struct Choice {
    UiText name;
    UiText title;
    UiText detail;
};
constexpr Choice methods[] = {
    {{L"Raw", L"原始数据"}, {L"Raw poses", L"原始数据"},
     {L"Outputs each valid sample directly. Useful as a baseline.", L"逐个输出原始有效样本，适合对照测试。"}},
    {{L"EMA", L"EMA"}, {L"Exponential smoothing (EMA)", L"指数平滑 · EMA"},
     {L"First-order low-pass filter. A lower cutoff reduces idle jitter and slows the response.",
      L"单极点低通。截止频率越低，静止时越稳，动作响应也越慢。"}},
    {{L"One Euro", L"One Euro"}, {L"One Euro adaptive filter", L"速度自适应 · One Euro"},
     {L"Smooths idle poses and raises the cutoff during faster motion. A good default for full-body tracking.",
      L"静止时平滑，动作越快截止频率越高，适合日常全身追踪。"}},
    {{L"Butterworth", L"Butterworth"}, {L"Second-order Butterworth", L"二阶低通 · Butterworth"},
     {L"Reduces high-frequency jitter. A quick reversal can cause overshoot.",
      L"二阶低通，抑制高频抖动较强，快速反向时可能出现回弹。"}},
    {{L"Moving average", L"滑动平均"}, {L"Moving average", L"滑动平均"},
     {L"Averages recent samples equally. A longer window adds smoothing and delay.",
      L"等权平均过去几帧。窗口越长，平滑越明显，延迟也越大。"}},
    {{L"Weighted average", L"加权平均"}, {L"Weighted moving average", L"加权移动平均"},
     {L"Weights recent samples more heavily, with less delay at the same window size.",
      L"近期样本权重较高，比同窗口的滑动平均更跟手。"}},
    {{L"Median", L"中值滤波"}, {L"Median filter", L"中值滤波"},
     {L"Takes the median per axis to suppress isolated spikes. Fast motion can look stepped.",
      L"逐轴取中值，适合孤立跳点。快速动作时可能有阶梯感。"}},
    {{L"Savitzky–Golay", L"Savitzky–Golay"}, {L"Savitzky–Golay quadratic fit", L"局部二次拟合 · Savitzky–Golay"},
     {L"Fits a quadratic at the newest sample using at least five frames. Preserves the slope with modest noise reduction.",
      L"使用至少 5 帧，在最新采样点拟合二次曲线。保留斜率，噪声抑制较弱。"}},
    {{L"α–β tracking", L"α–β 跟踪"}, {L"Alpha–beta velocity tracking", L"速度跟踪 · α–β"},
     {L"Tracks pose and velocity with fixed gains. Works well at steady speed and may overshoot a sudden stop.",
      L"用固定增益追踪姿态与速度。适合匀速动作，急停可能回弹。"}},
    {{L"Kalman", L"恒速 Kalman"}, {L"Constant-velocity Kalman", L"恒速 Kalman"},
     {L"Updates a constant-velocity estimate and its uncertainty using the sample interval. Can overshoot a sudden stop.",
      L"根据时间间隔更新恒速估计及不确定性。适合持续抖动，急停可能回弹。"}},
    {{L"Adaptive stabilization", L"动静自适应"}, {L"Adaptive stabilization", L"动静自适应"},
     {L"Small idle movements are smoothed heavily. Sustained movement and quick starts get a faster response. Use the smoothing slider.",
      L"静止时压住小抖动，连续移动、起步和快速变向时加快响应。用「平滑强度」调节。"}},
    {{L"Damped spring", L"阻尼弹簧"}, {L"Critically damped spring", L"临界阻尼弹簧"},
     {L"Smooths position and velocity together. A lower frequency gives softer stops and more lag.",
      L"同时平滑姿态和速度，适合想要柔和起停的动作。频率越低，动作越柔和，跟随越慢。"}},
};
constexpr Choice temporalChoices[] = {
    {{L"Direct output", L"直接输出"}, {L"Direct output", L"直接输出"},
     {L"Submits the latest filtered pose and adds no interpolation buffer. Filters still affect responsiveness.",
      L"直接提交最新滤波姿态，插帧缓冲为 0 ms。滤波本身会影响动作响应。"}},
    {{L"Buffered interpolation", L"缓冲插值"}, {L"Buffered interpolation", L"缓冲插值"},
     {L"Creates intermediate poses from received samples. If the sample interval exceeds the buffer, some updates hold the last pose.",
      L"用已收样本补齐中间姿态。采样间隔大于缓冲时，部分时刻会保持最新值。"}},
    {{L"Short prediction", L"限幅短时预测"}, {L"Limited short-term prediction", L"限幅短时预测"},
     {L"Uses recent velocity between packets, with limits on position and rotation. May briefly overshoot a sudden stop.",
      L"用最近速度补齐收包间隔，位置和旋转均限幅。急停时可能短暂超前。"}},
    {{L"Smooth curve", L"曲线插帧"}, {L"Shape-preserving curves", L"保形曲线插帧"},
     {L"Blends received poses without overshooting the endpoints. Allow at least one input interval. Good for capture.",
      L"沿已有轨迹补中间帧，位置限制在相邻采样范围内。缓冲建议至少一帧，适合录制动作。"}},
    {{L"Adaptive timing", L"智能插帧"}, {L"Adaptive timing", L"智能插帧"},
     {L"Adapts the buffer to packet timing. Fills short gaps with limited prediction and reduces it on braking or turns.",
      L"根据到包节奏自动调缓冲。有前后帧时走曲线，缺下一帧时短暂推算，刹停或变向会收住。"}},
};

struct FilterPreset {
    UiText name;
    FilterSettings settings;
};
constexpr FilterPreset profiles[] = {
    {{L"Everyday · Auto", L"日常 · 智能跟随"}, pico::everyday},
    {{L"Dance · Quick steps", L"跳舞 · 快速跟脚"}, pico::dance},
    {{L"Standing · Firm lock", L"站立 · 强力锁脚"}, pico::planted},
    {{L"Record · Smooth arcs", L"录制 · 柔和曲线"}, pico::recording},
    {{L"Unstable Wi-Fi", L"网络波动 · 稳定优先"}, pico::unevenLan},
    {{L"Low latency", L"低延迟"}, {}},
    {{L"Balanced", L"均衡"}, {.positionHz = 6, .rotationHz = 8, .positionBeta = 4}},
    {{L"Stability first", L"稳态优先"}, {.position = FilterKind::Butterworth, .rotation = FilterKind::Butterworth,
                  .positionHz = 6, .rotationHz = 8}},
    {{L"Smooth interpolation", L"平滑插帧"}, {.resample = Resample::Interpolate, .positionHz = 6, .rotationHz = 8, .positionBeta = 4}},
    {{L"Smooth motion", L"顺滑动作"}, {.resample = Resample::Interpolate, .positionHz = 11, .rotationHz = 14,
                  .rotationBeta = .9f, .bufferMs = 24}},
    {{L"Responsive interpolation", L"跟手插值"}, {.resample = Resample::Interpolate, .positionHz = 14, .rotationHz = 16,
                  .positionBeta = 4, .rotationBeta = 1, .bufferMs = 18}},
    {{L"Low-rate interpolation", L"低入包率插值"}, {.resample = Resample::Interpolate, .positionHz = 9, .rotationHz = 12,
                      .positionBeta = 3.5f, .rotationBeta = .9f, .bufferMs = 38}},
    {{L"Short prediction", L"短时预测"}, {.position = FilterKind::AlphaBeta, .resample = Resample::Predict}},
    {{L"Off", L"关闭"}, pico::rawTracking},
};

inline constexpr int offIndex = static_cast<int>(std::size(profiles)) - 1;

inline const wchar_t* presetHint(const FilterSettings& f) {
    if (f == pico::everyday)
        return tr(L"Stand still, walk, then lift one foot. The buffer follows the headset cadence and each foot locks separately.",
                  L"站稳时压住脚滑，开始走动时自动松开。插帧跟随头显节奏，适合日常 VRChat。");
    if (f == pico::dance)
        return tr(L"Faster starts and turns, with a light hold at rest. For deliberate sliding steps, lower foot lock to zero.",
                  L"抬脚、踢腿和转向响应更快，落地只轻锁。跳滑步时可把锁脚降到 0。");
    if (f == pico::planted)
        return tr(L"Holds horizontal drift while standing. Lift a foot or turn to release it. Reduce lock for slow shuffles.",
                  L"适合站姿聊天和拍照。双脚落稳后固定水平位置，抬脚或转身时释放。小碎步发黏就降低锁脚。");
    if (f == pico::recording)
        return tr(L"Uses a 34 ms buffer and smooth curves for cleaner movement in recordings. Stops without prediction.",
                  L"用 34 毫秒缓冲换取连贯的动作曲线，适合录制。走到最新姿态就停。");
    if (f == pico::unevenLan)
        return tr(L"Allows a longer buffer when arrivals vary. Use when motion pauses or jumps on Wi-Fi.",
                  L"收包忽快忽慢时允许更长缓冲，适合 Wi-Fi 偶尔卡顿的情况。");
    if (f == profiles[offIndex].settings)
        return tr(L"Raw positions and rotations. Filtering, foot lock, prediction and interpolation are off.",
                  L"直接查看原始姿态。滤波、锁脚、预测、插帧和跳点抑制已关闭。");
    if (f.resample == Resample::Smart || f.position == FilterKind::Adaptive || f.rotation == FilterKind::Adaptive)
        return tr(L"Raise smoothing to reduce jitter. Lower it for quicker movement. Foot lock controls horizontal drift separately.",
                  L"静止时抖动就加大平滑，动作偏慢就降低平滑。锁脚单独控制落地后的水平滑移。");
    return temporalChoices[static_cast<unsigned>(f.resample)].detail.get();
}

struct RolePreset { UiText label; unsigned mask; };
constexpr RolePreset rolePresets[] = {
    {{L"Waist + feet", L"腰部 + 双脚"}, pico::defaultMask}, {{L"Feet only", L"双脚"}, 6},
    {{L"Lower body (5)", L"下半身 5 点"}, 31}, {{L"Full body (8)", L"全身 8 点"}, 255},
    {{L"All 14 points", L"全部 14 点"}, pico::roleMask}, {{L"Off", L"关闭"}, 0},
};

struct Description { UiText title; UiText text; };
constexpr Description guide[] = {
    {{L"Start with the movement", L"先看动作，再选预设"},
     {L"Everyday balances response and stability. For foot sliding choose Standing. For fast turns choose Dance. Record smooths arcs with more delay. Unstable Wi-Fi allows a larger buffer. Off gives the raw signal.",
      L"日常先选「智能跟随」。站着脚滑选「强力锁脚」，踢腿转身选「快速跟脚」，录视频选「柔和曲线」。收包不稳就选「网络波动」。用「关闭」查看原始动作。"}},
    {{L"Foot lock · 0 to 100", L"锁脚强度 · 0 到 100"},
     {L"Zero disables contact correction. Start at 80 for standing, 30–50 for dance. At 100 the planted support point stays fixed horizontally. Each foot releases on lift, translation or pivot. Height and rotation are preserved. The driver can use ankle data even when you only enable the feet.",
      L"0 关闭锁脚。站姿先用 80，跳舞可用 30–50，100 会固定落稳后的水平支点。左右脚分别判断，抬脚、迈步和转向都会松开。脚部高度和朝向继续跟随。只启用双脚时，驱动也会利用可用的脚踝数据。"}},
    {{L"Reading the graph", L"怎么看对比图"},
     {L"Orange is incoming position, green is the submitted motion, both in headset space. Watch the green line flatten when planted and follow promptly on lift. The offline demo runs your current settings on a simulated step.",
      L"橙线是头显原始位置，绿线是处理后的动作，使用同一头显坐标系。站稳时看绿线能否走平，抬脚时看它能否及时跟上。未串流时可以用模拟动作试设置。"}},
    {methods[10].title, methods[10].detail}, {methods[11].title, methods[11].detail},
    {methods[0].title, methods[0].detail}, {methods[1].title, methods[1].detail},
    {methods[2].title, methods[2].detail}, {methods[3].title, methods[3].detail},
    {methods[4].title, methods[4].detail}, {methods[5].title, methods[5].detail},
    {methods[6].title, methods[6].detail}, {methods[7].title, methods[7].detail},
    {methods[8].title, methods[8].detail}, {methods[9].title, methods[9].detail},
    {temporalChoices[4].title, temporalChoices[4].detail},
    {temporalChoices[3].title, temporalChoices[3].detail},
    {temporalChoices[1].title, temporalChoices[1].detail},
    {temporalChoices[2].title, temporalChoices[2].detail},
    {temporalChoices[0].title, temporalChoices[0].detail},
    {{L"Update rate and timing", L"提交频率和时间"},
     {L"The driver targets 180 updates/s by default. SteamVR updates can include held poses. The actual game frame rate depends on the game and headset. A 35 Hz source sends a sample about every 29 ms. A 72 Hz source takes about 14 ms.",
      L"驱动默认每秒提交 180 次，可能包含沿用上次姿态的提交。游戏帧率取决于游戏和头显。35 Hz 输入约每 29 毫秒一帧，72 Hz 输入约每 14 毫秒一帧。"}},
    {{L"Adjust the parameters", L"参数调整"},
     {L"Hz is the cutoff for EMA, One Euro, and Butterworth. Alpha–beta and Kalman use it to control response strength. "
      L"A higher cutoff responds faster. Raising One Euro β reduces smoothing during fast motion. Start window filters at "
      L"three frames, or use five or seven for the quadratic fit. Enable spike rejection for isolated jumps.",
      L"EMA、One Euro 和 Butterworth 的 Hz 表示截止频率。α–β 和 Kalman 用同一控件调节响应强度。"
      L"Hz 越高通常越跟手。One Euro 的 β 越大，快速动作时平滑越弱。窗口类算法可从 3 帧开始，"
      L"二次拟合用 5 或 7 帧。遇到孤立跳点时可开启跳点抑制。"}},
};
}
