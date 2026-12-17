#pragma once

#include "openxr.h"
#include "protocol.hpp"

namespace pico {

// PICO Unity Integration SDK 3.1.0's motion tracking structures and the matching
// OpenXR entry points found in PICO OS 5.13.7. XR_BD_motion_tracking is vendor-specific.
inline constexpr char motionExtension[] = "XR_BD_motion_tracking";
struct TrackerSerial { char value[24]; };
struct ConnectionState {
    int32_t count;
    TrackerSerial serials[maxPhysical];
};
struct MotionLocation {
    XrPosef pose;
    float derivatives[12];
};
struct alignas(8) MotionLocations {
    TrackerSerial serial;
    MotionLocation local;
    uint8_t confidence;
    uint8_t padding[3];
    MotionLocation global;
};
static_assert(sizeof(ConnectionState) == 148);
static_assert(sizeof(MotionLocations) == 184);
static_assert(offsetof(MotionLocations, confidence) == 100);
static_assert(offsetof(MotionLocations, global) == 104);

using GetMotionConnections = XrResult (XRAPI_PTR*)(XrInstance, ConnectionState*);
using GetMotionMode = XrResult (XRAPI_PTR*)(XrInstance, int32_t*);
using GetMotionLocations = XrResult (XRAPI_PTR*)(XrInstance, XrTime, const TrackerSerial*, MotionLocations*);
using GetBodyState = XrResult (XRAPI_PTR*)(XrInstance, int32_t*, int32_t*);

} // namespace pico
