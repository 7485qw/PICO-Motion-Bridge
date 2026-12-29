#include <jni.h>
#include <time.h>
#include <EGL/egl.h>

#define XR_USE_PLATFORM_ANDROID
#define XR_USE_TIMESPEC
#define XR_USE_GRAPHICS_API_OPENGL_ES
#include "openxr_platform.h"
#include "android_capture.hpp"

#include <thread>

namespace {
using pico::android::Capture;
using pico::android::Clock;
using namespace std::chrono_literals;

enum Stage { initializing, loader, extensions, instance, system, session, spaces,
             waiting, sampling, runtimeLost, invalidSetup, nativeLoadError, overlaySetup, overlayWaiting };
constexpr XrPosef identity{{0, 0, 0, 1}, {0, 0, 0}};
constexpr auto timeExtension = XR_KHR_CONVERT_TIMESPEC_TIME_EXTENSION_NAME;

bool canLocate(XrSessionState state, bool began) {
    // PICO OS 5.13.7 can dereference a null runtime object when locating
    // VIEW in LOCAL before the headless session starts.
    return began && (state == XR_SESSION_STATE_SYNCHRONIZED ||
                     state == XR_SESSION_STATE_VISIBLE || state == XR_SESSION_STATE_FOCUSED);
}

template<class Fn>
Fn get(XrInstance instance, const char* name) {
    PFN_xrVoidFunction fn = nullptr;
    return XR_SUCCEEDED(xrGetInstanceProcAddr(instance, name, &fn)) ? reinterpret_cast<Fn>(fn) : nullptr;
}

struct Diagnostics {
    JNIEnv* env;
    jobject worker;
    jmethodID keepGoing;
    jmethodID report;

    bool running() const { return env->CallBooleanMethod(worker, keepGoing) == JNI_TRUE; }

    void publish(Stage stage, XrSessionState state, XrResult result, const pico::Packet& data = {},
                 bool pc = false, int hz = 0, int poseHz = 0) const {
        env->CallVoidMethod(worker, report, jint(stage), jint(state), jint(result),
                            jint(__builtin_popcount(data.validMask)), jint(__builtin_popcount(data.objectMask)),
                            jint(data.physicalCount) - 1, jboolean(data.headValid != 0), jboolean(pc),
                            jint(hz), jint(data.status), jint(data.bodyMessage), jint(poseHz));
    }
};

struct OverlayGraphics {
    EGLDisplay display = EGL_NO_DISPLAY;
    EGLConfig config = nullptr;
    EGLContext context = EGL_NO_CONTEXT;
    EGLSurface surface = EGL_NO_SURFACE;

    bool init() {
        display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
        if (display == EGL_NO_DISPLAY || !eglInitialize(display, nullptr, nullptr) ||
            !eglBindAPI(EGL_OPENGL_ES_API)) return false;
        const EGLint format[] = {EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE,
                                 EGL_OPENGL_ES3_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8,
                                 EGL_BLUE_SIZE, 8, EGL_NONE};
        EGLint count = 0;
        if (!eglChooseConfig(display, format, &config, 1, &count) || count == 0) return false;
        const EGLint api[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
        context = eglCreateContext(display, config, EGL_NO_CONTEXT, api);
        if (context == EGL_NO_CONTEXT) return false;
        const EGLint size[] = {EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
        surface = eglCreatePbufferSurface(display, config, size);
        return surface != EGL_NO_SURFACE && eglMakeCurrent(display, surface, surface, context);
    }

    ~OverlayGraphics() {
        if (display == EGL_NO_DISPLAY) return;
        if (eglGetCurrentContext() == context && context != EGL_NO_CONTEXT)
            eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (surface != EGL_NO_SURFACE) eglDestroySurface(display, surface);
        if (context != EGL_NO_CONTEXT) eglDestroyContext(display, context);
        eglTerminate(display);
    }
};

struct Resources {
    Capture& capture;
    XrSpace local = XR_NULL_HANDLE;
    XrSpace view = XR_NULL_HANDLE;

    ~Resources() {
        const auto session = capture.session;
        capture.clearSession();
        if (view) xrDestroySpace(view);
        if (local) xrDestroySpace(local);
        if (session) xrDestroySession(session);
        if (capture.instance) xrDestroyInstance(capture.instance);
        capture.instance = XR_NULL_HANDLE;
    }
};

bool recoverable(XrResult result) {
    return result == XR_ERROR_LIMIT_REACHED || result == XR_ERROR_RUNTIME_FAILURE ||
           result == XR_ERROR_INSTANCE_LOST || result == XR_ERROR_SESSION_LOST ||
           result == XR_ERROR_FORM_FACTOR_UNAVAILABLE || result == XR_ERROR_RUNTIME_UNAVAILABLE;
}

int run(const Diagnostics& ui, jobject context, Capture& capture, bool overlay, bool quietFallback) {
    XrSessionState state = XR_SESSION_STATE_UNKNOWN;
    const auto fail = [&](Stage stage, XrResult result) {
        if (overlay && quietFallback && state == XR_SESSION_STATE_UNKNOWN) {
            __android_log_print(ANDROID_LOG_WARN, "PicoMotionBridge",
                                "OpenXR overlay setup unavailable: stage %d result %d", stage, result);
            return 2;
        }
        ui.publish(stage, state, result);
        return recoverable(result) ? 1 : -1;
    };
    ui.publish(overlay ? overlaySetup : initializing, state, XR_SUCCESS);
    OverlayGraphics graphics;
    Resources resources{capture};
    JavaVM* vm = nullptr;
    if (ui.env->GetJavaVM(&vm) != JNI_OK) return fail(loader, XR_ERROR_INITIALIZATION_FAILED);
    const auto initialize = get<PFN_xrInitializeLoaderKHR>(XR_NULL_HANDLE, "xrInitializeLoaderKHR");
    if (!initialize) return fail(loader, XR_ERROR_FUNCTION_UNSUPPORTED);
    XrLoaderInitInfoAndroidKHR androidLoader{XR_TYPE_LOADER_INIT_INFO_ANDROID_KHR, nullptr, vm, context};
    auto result = initialize(reinterpret_cast<const XrLoaderInitInfoBaseHeaderKHR*>(&androidLoader));
    if (XR_FAILED(result)) return fail(loader, result);

    uint32_t count = 0;
    result = xrEnumerateInstanceExtensionProperties(nullptr, 0, &count, nullptr);
    if (XR_FAILED(result)) return fail(extensions, result);
    if (!count || count > 1024) return fail(extensions, XR_ERROR_EXTENSION_NOT_PRESENT);
    std::array<XrExtensionProperties, 1024> available{};
    for (uint32_t i = 0; i < count; ++i) available[i].type = XR_TYPE_EXTENSION_PROPERTIES;
    result = xrEnumerateInstanceExtensionProperties(nullptr, count, &count, available.data());
    if (XR_FAILED(result)) return fail(extensions, result);
    if (count > available.size()) return fail(extensions, XR_ERROR_SIZE_INSUFFICIENT);
    const auto supports = [&](const char* name) {
        return std::any_of(available.begin(), available.begin() + count, [name](const auto& item) {
            return std::strcmp(item.extensionName, name) == 0;
        });
    };
    const bool hasOverlay = supports(XR_EXTX_OVERLAY_EXTENSION_NAME) &&
                            supports(XR_KHR_OPENGL_ES_ENABLE_EXTENSION_NAME);
    const bool hasHeadless = supports(XR_MND_HEADLESS_EXTENSION_NAME);
    __android_log_print(ANDROID_LOG_INFO, "PicoMotionBridge",
                        "OpenXR capabilities: overlay=%d headless=%d", hasOverlay, hasHeadless);
    if (overlay ? !hasOverlay : !hasHeadless) return fail(session, XR_ERROR_EXTENSION_NOT_PRESENT);
    const bool hasTime = !overlay && supports(timeExtension);
    if (!overlay && !hasTime) return fail(spaces, XR_ERROR_EXTENSION_NOT_PRESENT);
    bool hasBody = supports(XR_BD_BODY_TRACKING_EXTENSION_NAME);
    bool hasObjects = supports(pico::motionExtension);
    if (!hasBody && !hasObjects) return fail(extensions, XR_ERROR_EXTENSION_NOT_PRESENT);

    const bool needsAndroidInfo = supports(XR_KHR_ANDROID_CREATE_INSTANCE_EXTENSION_NAME);
    XrInstanceCreateInfoAndroidKHR androidInstance{XR_TYPE_INSTANCE_CREATE_INFO_ANDROID_KHR, nullptr, vm, context};
    std::array<const char*, 5> enable{};
    uint32_t enabled = 0;
    if (overlay) {
        enable[enabled++] = XR_EXTX_OVERLAY_EXTENSION_NAME;
        enable[enabled++] = XR_KHR_OPENGL_ES_ENABLE_EXTENSION_NAME;
    } else {
        enable[enabled++] = XR_MND_HEADLESS_EXTENSION_NAME;
        enable[enabled++] = timeExtension;
    }
    if (needsAndroidInfo) enable[enabled++] = XR_KHR_ANDROID_CREATE_INSTANCE_EXTENSION_NAME;
    if (hasBody) enable[enabled++] = XR_BD_BODY_TRACKING_EXTENSION_NAME;
    if (hasObjects) enable[enabled++] = pico::motionExtension;
    XrInstanceCreateInfo instanceInfo{};
    instanceInfo.type = XR_TYPE_INSTANCE_CREATE_INFO;
    instanceInfo.next = needsAndroidInfo ? &androidInstance : nullptr;
    std::strcpy(instanceInfo.applicationInfo.applicationName, "PICO Motion Bridge");
    instanceInfo.applicationInfo.applicationVersion = 1;
    instanceInfo.applicationInfo.apiVersion = XR_MAKE_VERSION(1, 0, 0);
    instanceInfo.enabledExtensionCount = enabled;
    instanceInfo.enabledExtensionNames = enable.data();
    result = xrCreateInstance(&instanceInfo, &capture.instance);
    if (result == XR_ERROR_EXTENSION_NOT_PRESENT && hasBody && hasObjects) {
        capture.instance = XR_NULL_HANDLE;
        --instanceInfo.enabledExtensionCount;
        result = xrCreateInstance(&instanceInfo, &capture.instance);
        hasObjects = false;
    }
    if (XR_FAILED(result)) return fail(instance, result);

    XrSystemId systemId = XR_NULL_SYSTEM_ID;
    const XrSystemGetInfo systemInfo{XR_TYPE_SYSTEM_GET_INFO, nullptr, XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY};
    result = xrGetSystem(capture.instance, &systemInfo, &systemId);
    if (XR_FAILED(result)) return fail(system, result);
    capture.create = nullptr;
    capture.destroy = nullptr;
    capture.locate = nullptr;
    capture.getBodyState = nullptr;
    capture.getConnections = nullptr;
    capture.getMode = nullptr;
    capture.getLocations = nullptr;
    if (hasBody) {
        XrSystemBodyTrackingPropertiesBD bodyProps{XR_TYPE_SYSTEM_BODY_TRACKING_PROPERTIES_BD, nullptr, XR_FALSE};
        XrSystemProperties properties{};
        properties.type = XR_TYPE_SYSTEM_PROPERTIES;
        properties.next = &bodyProps;
        if (XR_SUCCEEDED(xrGetSystemProperties(capture.instance, systemId, &properties))) {
            hasBody = bodyProps.supportsBodyTracking == XR_TRUE;
        }
    }
    if (hasBody) {
        capture.create = get<PFN_xrCreateBodyTrackerBD>(capture.instance, "xrCreateBodyTrackerBD");
        capture.destroy = get<PFN_xrDestroyBodyTrackerBD>(capture.instance, "xrDestroyBodyTrackerBD");
        capture.locate = get<PFN_xrLocateBodyJointsBD>(capture.instance, "xrLocateBodyJointsBD");
        capture.getBodyState = get<pico::GetBodyState>(capture.instance, "xrGetBodyTrackingStateBD");
    }
    capture.bodyAvailable = hasBody && capture.create && capture.destroy && capture.locate;
    if (hasObjects) {
        capture.getConnections = get<pico::GetMotionConnections>(capture.instance, "xrGetMotionTrackerConnectStateBD");
        capture.getMode = get<pico::GetMotionMode>(capture.instance, "xrGetMotionTrackerModeBD");
        capture.getLocations = get<pico::GetMotionLocations>(capture.instance, "xrGetMotionTrackerLocationsBD");
    }
    if (!capture.bodyAvailable && !(capture.getMode && capture.getLocations))
        return fail(extensions, XR_ERROR_FEATURE_UNSUPPORTED);

    const auto convert = hasTime
        ? get<PFN_xrConvertTimespecTimeToTimeKHR>(capture.instance, "xrConvertTimespecTimeToTimeKHR") : nullptr;
    if (!overlay && !convert) return fail(spaces, XR_ERROR_FUNCTION_UNSUPPORTED);
    capture.createSpace = xrCreateReferenceSpace;
    capture.locateSpace = xrLocateSpace;
    capture.destroySpace = xrDestroySpace;
    XrSessionCreateInfo sessionInfo{XR_TYPE_SESSION_CREATE_INFO, nullptr, 0, systemId};
    XrEnvironmentBlendMode blend = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    const XrSessionCreateInfoOverlayEXTX overlayInfo{XR_TYPE_SESSION_CREATE_INFO_OVERLAY_EXTX, nullptr, 0, 0};
    XrGraphicsBindingOpenGLESAndroidKHR binding{XR_TYPE_GRAPHICS_BINDING_OPENGL_ES_ANDROID_KHR,
                                               &overlayInfo, EGL_NO_DISPLAY, nullptr, EGL_NO_CONTEXT};
    if (overlay) {
        const auto requirements = get<PFN_xrGetOpenGLESGraphicsRequirementsKHR>(
            capture.instance, "xrGetOpenGLESGraphicsRequirementsKHR");
        if (!requirements) return fail(overlaySetup, XR_ERROR_FUNCTION_UNSUPPORTED);
        XrGraphicsRequirementsOpenGLESKHR limits{XR_TYPE_GRAPHICS_REQUIREMENTS_OPENGL_ES_KHR, nullptr, 0, 0};
        result = requirements(capture.instance, systemId, &limits);
        if (XR_FAILED(result)) return fail(overlaySetup, result);
        if (!graphics.init()) return fail(overlaySetup, XR_ERROR_GRAPHICS_DEVICE_INVALID);
        binding.display = graphics.display;
        binding.config = graphics.config;
        binding.context = graphics.context;
        sessionInfo.next = &binding;
        uint32_t countModes = 0;
        std::array<XrEnvironmentBlendMode, 8> modes{};
        result = xrEnumerateEnvironmentBlendModes(capture.instance, systemId,
            XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, uint32_t(modes.size()), &countModes, modes.data());
        if (XR_FAILED(result) || !countModes || countModes > modes.size())
            return fail(overlaySetup, XR_FAILED(result) ? result : XR_ERROR_ENVIRONMENT_BLEND_MODE_UNSUPPORTED);
        blend = modes[0];
    }
    result = xrCreateSession(capture.instance, &sessionInfo, &capture.session);
    if (XR_FAILED(result)) return fail(session, result);
    __android_log_print(ANDROID_LOG_INFO, "PicoMotionBridge", "Created %s OpenXR session",
                        overlay ? "secondary overlay" : "headless");
    XrReferenceSpaceCreateInfo desc{XR_TYPE_REFERENCE_SPACE_CREATE_INFO, nullptr, XR_REFERENCE_SPACE_TYPE_LOCAL, identity};
    result = xrCreateReferenceSpace(capture.session, &desc, &resources.local);
    if (XR_FAILED(result)) return fail(spaces, result);
    desc.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;
    result = xrCreateReferenceSpace(capture.session, &desc, &resources.view);
    if (XR_FAILED(result)) return fail(spaces, result);

    auto nextReport = Clock::now();
    auto nextTick = Clock::now();
    auto previousReport = nextReport;
    int frames = 0, poses = 0;
    const auto overlayReadyDeadline = Clock::now() + 7s;
    while (ui.running()) {
        const auto now = Clock::now();
        for (unsigned i = 0; i < 32; ++i) {
            XrEventDataBuffer event{};
            event.type = XR_TYPE_EVENT_DATA_BUFFER;
            result = xrPollEvent(capture.instance, &event);
            if (result == XR_EVENT_UNAVAILABLE) break;
            if (XR_FAILED(result)) return fail(runtimeLost, result);
            if (event.type == XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING) return fail(runtimeLost, XR_ERROR_INSTANCE_LOST);
            if (event.type == XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING) {
                const auto& change = *reinterpret_cast<const XrEventDataReferenceSpaceChangePending*>(&event);
                if (change.session == capture.session && change.referenceSpaceType == XR_REFERENCE_SPACE_TYPE_LOCAL)
                    capture.resetTime = change.changeTime;
            }
            if (event.type != XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) continue;
            const auto& change = *reinterpret_cast<const XrEventDataSessionStateChanged*>(&event);
            if (change.session != capture.session) continue;
            state = change.state;
            if (state == XR_SESSION_STATE_READY && !capture.running) {
                const XrSessionBeginInfo begin{XR_TYPE_SESSION_BEGIN_INFO, nullptr, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO};
                result = xrBeginSession(capture.session, &begin);
                if (result == XR_SESSION_LOSS_PENDING) return fail(runtimeLost, XR_ERROR_SESSION_LOST);
                if (XR_FAILED(result)) return fail(session, result);
                capture.running = true;
                ++capture.epoch;
            } else if (state == XR_SESSION_STATE_STOPPING && capture.running) {
                capture.running = false;
                capture.releaseBody();
                result = xrEndSession(capture.session);
                if (XR_FAILED(result)) return fail(runtimeLost, result);
                ++capture.epoch;
            } else if (state == XR_SESSION_STATE_EXITING || state == XR_SESSION_STATE_LOSS_PENDING) {
                return fail(runtimeLost, XR_ERROR_SESSION_LOST);
            }
        }
        pico::Packet packet{};
        packet.bodyMessage = -1;
        packet.status = pico::Status::Paused;
        XrResult sampleResult = XR_SUCCESS;
        constexpr auto flags = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
        const bool locating = canLocate(state, capture.running);
        if (overlay && quietFallback && !capture.running && now >= overlayReadyDeadline) {
            __android_log_print(ANDROID_LOG_WARN, "PicoMotionBridge", "Secondary overlay did not reach READY");
            return 2;
        }
        XrTime time = 0;
        bool frameBegun = false;
        if (overlay && capture.running) {
            XrFrameState frame{XR_TYPE_FRAME_STATE, nullptr, 0, 0, XR_FALSE};
            result = xrWaitFrame(capture.session, nullptr, &frame);
            if (XR_FAILED(result) || result == XR_SESSION_LOSS_PENDING)
                return fail(runtimeLost, result == XR_SESSION_LOSS_PENDING ? XR_ERROR_SESSION_LOST : result);
            result = xrBeginFrame(capture.session, nullptr);
            if (XR_FAILED(result) || result == XR_SESSION_LOSS_PENDING)
                return fail(runtimeLost, result == XR_SESSION_LOSS_PENDING ? XR_ERROR_SESSION_LOST : result);
            frameBegun = true;
            time = frame.predictedDisplayTime;
        } else if (locating) {
            struct timespec clock{};
            if (clock_gettime(CLOCK_MONOTONIC, &clock) == 0) {
                sampleResult = convert(capture.instance, &clock, &time);
            } else {
                sampleResult = XR_ERROR_TIME_INVALID;
            }
        }
        if (locating && time > 0 && XR_SUCCEEDED(sampleResult)) {
                XrSpaceLocation location{XR_TYPE_SPACE_LOCATION, nullptr, 0, {}};
                const auto headResult = xrLocateSpace(resources.view, resources.local, time, &location);
                if (headResult == XR_ERROR_SESSION_LOST || headResult == XR_ERROR_INSTANCE_LOST ||
                    headResult == XR_SESSION_LOSS_PENDING)
                    return fail(runtimeLost, XR_ERROR_SESSION_LOST);
                const auto head = pico::android::fromXr(location.pose);
                const bool headValid = headResult == XR_SUCCESS && (location.locationFlags & flags) == flags;
                packet = capture.sample(resources.local, time, headValid ? &head : nullptr, now);
                sampleResult = static_cast<XrResult>(packet.xrResult);
                if (sampleResult == XR_ERROR_SESSION_LOST || sampleResult == XR_ERROR_INSTANCE_LOST ||
                    sampleResult == XR_SESSION_LOSS_PENDING)
                    return fail(runtimeLost, XR_ERROR_SESSION_LOST);
                if (!packet.headValid && !XR_FAILED(sampleResult) && XR_FAILED(headResult)) sampleResult = headResult;
        } else if (XR_FAILED(sampleResult)) {
            packet.status = pico::Status::TrackerError;
            packet.xrResult = sampleResult;
        }
        if (frameBegun) {
            const XrFrameEndInfo end{XR_TYPE_FRAME_END_INFO, nullptr, time, blend, 0, nullptr};
            result = xrEndFrame(capture.session, &end);
            if (XR_FAILED(result) || result == XR_SESSION_LOSS_PENDING)
                return fail(runtimeLost, result == XR_SESSION_LOSS_PENDING ? XR_ERROR_SESSION_LOST : result);
        }
        const bool poseAvailable = packet.headValid && (packet.validMask || packet.objectMask);
        if (capture.sender.send(packet, time)) {
            ++frames;
            if (poseAvailable) ++poses;
        }
        if (now >= nextReport) {
            const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - previousReport).count();
            const auto hz = elapsed > 0 ? int(frames * 1000 / elapsed) : 0;
            const auto poseHz = elapsed > 0 ? int(poses * 1000 / elapsed) : 0;
            const auto stage = locating ? sampling : overlay ? overlayWaiting : waiting;
            ui.publish(stage, state, sampleResult, packet,
                       capture.sender.receiverOnline(), hz, poseHz);
            nextReport = now + 500ms;
            previousReport = now;
            frames = poses = 0;
        }
        if (!frameBegun) {
            const auto interval = locating ? 16667us : 50ms;
            nextTick = std::max(nextTick + interval, Clock::now());
            std::this_thread::sleep_until(nextTick);
        }
    }
    if (capture.running) xrRequestExitSession(capture.session);
    return 0;
}
} // namespace

extern "C" JNIEXPORT jint JNICALL
Java_io_picotrackers_motionbridge_BridgeService_00024Worker_nativeRun(
    JNIEnv* env, jobject worker, jobject context, jstring ip, jint port) {
    const auto cls = env->GetObjectClass(worker);
    Diagnostics ui{env, worker, env->GetMethodID(cls, "keepGoing", "()Z"),
                   env->GetMethodID(cls, "report", "(IIIIIIZZIIII)V")};
    if (env->ExceptionCheck()) return -1;
    in_addr address{};
    const auto* input = env->GetStringUTFChars(ip, nullptr);
    const bool parsed = input && inet_pton(AF_INET, input, &address) == 1;
    if (input) env->ReleaseStringUTFChars(ip, input);
    const auto first = ntohl(address.s_addr) >> 24;
    if (!parsed || first == 0 || first == 127 || first >= 224 || port < 1 || port > 65535) {
        ui.publish(invalidSetup, XR_SESSION_STATE_UNKNOWN, XR_ERROR_VALIDATION_FAILURE);
        return -1;
    }
    Capture capture(address, uint16_t(port));
    bool overlay = true;
    int result;
    do {
        result = run(ui, context, capture, overlay, overlay);
        if (result == 2) {
            overlay = false;
            result = 1;
            continue;
        }
        for (int i = 0; result == 1 && i < 20 && ui.running(); ++i) std::this_thread::sleep_for(100ms);
    } while (result == 1 && ui.running());
    return result;
}
