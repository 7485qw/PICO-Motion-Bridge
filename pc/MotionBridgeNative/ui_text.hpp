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
};

struct FilterPreset {
    UiText name;
    FilterSettings settings;
};
constexpr FilterPreset profiles[] = {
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
    {{L"Off", L"关闭"}, {.position = FilterKind::Raw, .rotation = FilterKind::Raw, .rejectSpikes = false}},
};

struct RolePreset { UiText label; unsigned mask; };
constexpr RolePreset rolePresets[] = {
    {{L"Waist + feet", L"腰部 + 双脚"}, pico::defaultMask}, {{L"Feet only", L"双脚"}, 6},
    {{L"Lower body (5)", L"下半身 5 点"}, 31}, {{L"Full body (8)", L"全身 8 点"}, 255},
    {{L"All 14 points", L"全部 14 点"}, pico::roleMask}, {{L"Off", L"关闭"}, 0},
};

struct Description { UiText title; UiText text; };
constexpr Description guide[] = {
    {{L"Pick a preset", L"先选一个预设"},
     {L"Try Low latency for walking, dancing, and quick steps. Use Balanced or Stability first for slow poses. "
      L"If movement looks stepped, try Smooth interpolation. Use Off to compare raw input.",
      L"走动、跳舞或快速抬脚，先用「低延迟」。站姿或慢动作可试「均衡」或「稳态优先」。"
      L"动作有阶梯感可试「平滑插帧」。可用「关闭」比较头显原始输入。"}},
    {methods[0].title, methods[0].detail}, {methods[1].title, methods[1].detail},
    {methods[2].title, methods[2].detail}, {methods[3].title, methods[3].detail},
    {methods[4].title, methods[4].detail}, {methods[5].title, methods[5].detail},
    {methods[6].title, methods[6].detail}, {methods[7].title, methods[7].detail},
    {methods[8].title, methods[8].detail}, {methods[9].title, methods[9].detail},
    {{L"Output modes", L"直接输出、缓冲插值与短时预测"},
     {L"Direct output adds no interpolation delay. Buffered interpolation uses received samples with up to 40 ms of buffering. "
      L"Short prediction uses recent velocity for up to 16 ms and can overshoot. Pick either interpolation or prediction.",
      L"直接输出的插帧缓冲为 0 ms。缓冲插值用已有样本补齐中间姿态，上限 40 ms。短时预测按近期速度推进，"
      L"最多 16 ms，急停时可能短暂超前。预测和插值只能选一种。"}},
    {{L"Adjust the parameters", L"参数调整"},
     {L"Hz is the cutoff for EMA, One Euro, and Butterworth. Alpha–beta and Kalman use it to control response strength. "
      L"A higher cutoff responds faster. Raising One Euro β reduces smoothing during fast motion. Start window filters at "
      L"three frames, or use five or seven for the quadratic fit. Enable spike rejection for isolated jumps.",
      L"EMA、One Euro 和 Butterworth 的 Hz 表示截止频率。α–β 和 Kalman 用同一控件调节响应强度。"
      L"Hz 越高通常越跟手。One Euro 的 β 越大，快速动作时平滑越弱。窗口类算法可从 3 帧开始，"
      L"二次拟合用 5 或 7 帧。遇到孤立跳点时可开启跳点抑制。"}},
};
}
