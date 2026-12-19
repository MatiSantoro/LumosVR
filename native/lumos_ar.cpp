#include <jni.h>
#include <android/log.h>
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

void check(XrResult result, const char* operation) {
    if (XR_FAILED(result))
        throw std::runtime_error(std::string(operation) + " (" + std::to_string(result) + ")");
}
#define XR(expr) check((expr), #expr)
template <class T> T extension(XrInstance instance, const char* name) {
    PFN_xrVoidFunction function = nullptr;
    XR(xrGetInstanceProcAddr(instance, name, &function));
    return reinterpret_cast<T>(function);
}
const XrPosef identity = {{0, 0, 0, 1}, {0, 0, 0}};
#include "gesture.h"
#include "stretch_audio.h"
#define FN(name) extension<PFN_##name>(instance, #name)
#define LOG_ERROR(...) __android_log_print(ANDROID_LOG_ERROR, "Lumos AR", __VA_ARGS__)
#define LOG_INFO(...) __android_log_print(ANDROID_LOG_INFO, "Lumos AR", __VA_ARGS__)
V pos(XrPosef p) {
    return {p.position.x, p.position.y, p.position.z};
}
V rotate(XrPosef pose, V v) {
    auto q = pose.orientation;
    V axis{q.x, q.y, q.z};
    return v + axis.cross(v * q.w + axis.cross(v)) * 2;
}
#include "draw.h"
#include "anchors.h"
#include "editor.h"
#include "light_scan.h"
#include "scene.h"

struct LumosAR {
    JNIEnv* env;
    jobject activity;
    jclass type;
    jfieldID closing;
    jmethodID count, state, pull, pullResult, name, notice, anchor, save, change, colorable, label, hidden,
        setHidden, savePrimaryRight, setupMessage, noticeMessage, identify, sample, level, dim;
    XrInstance instance{};
    XrSystemId system{};
    XrSession session{};
    XrSpace local{}, view{};
    XrPassthroughFB pass{};
    XrPassthroughLayerFB layer{};
    XrHandTrackerEXT trackers[2]{};
    PFN_xrLocateHandJointsEXT locateJoints{};
    EGLDisplay display = EGL_NO_DISPLAY;
    EGLContext context = EGL_NO_CONTEXT;
    EGLSurface pbuffer = EGL_NO_SURFACE;
    struct Eye {
        XrSwapchain chain{};
        int w, h;
        std::vector<XrSwapchainImageOpenGLESKHR> images;
    } eyes[2];
    bool active = false, quit = false, focused = false;
    Draw draw;
    Anchors anchors;
    Gesture gesture;
    SceneGesture scene;
    jmethodID listen, plan;
    float cameraRead = -1, poseLogged = 0;
    DropperGesture pipette;
    bool sampling = false;
    static constexpr int side = 65;  // ColorSample.SIDE
    jint patch[side * side]{};
    std::vector<Light> lights;
    std::vector<std::string> names;
    V head, forward, right, up;
    Hands hands;
    float t = 0, lastSync = -1;
    XrTime first = 0;
    bool setup = false;
    Editor editor;
    LightScan scan;
    Pocket pocket;
    ModePinch modePinch;
    int homeStatus = 0;
    int saved = -1;
    float savedAt = -1;
    float errorUntil = 0;
    Flight flight;
    ParticleFlow flow;
    AimArc aimArc;
    float flightSeed = 0;
    Afterglow afterglow;
    StretchAudio sound;
    struct Burst {
        V center;
        float time = -1;
        int color = 0;
        struct End {
            V pos;
            int color;
            float seed;
        };
        std::vector<End> ends;
    } burst;

    LumosAR(JNIEnv* e, jobject a) : env(e), activity(a) {
        type = env->GetObjectClass(a);
        auto primaryRight = env->GetMethodID(type, "primaryRight", "(Z)Z");
        savePrimaryRight = env->GetMethodID(type, "savePrimaryRight", "(Z)V");
        bool rightHanded = env->CallBooleanMethod(a, primaryRight, Config::dominantHand == HandSide::Right);
        hands.dominant = rightHanded ? HandSide::Right : HandSide::Left;
        closing = env->GetFieldID(type, "closing", "Z");
        listen = env->GetMethodID(type, "listen", "(I)I");
        plan = env->GetMethodID(type, "plan", "([I)[I");
        level = env->GetMethodID(type, "level", "(I)I");
        dim = env->GetMethodID(type, "dim", "(II)V");
        sample = env->GetMethodID(type, "sample", "(Z)[I");
        count = env->GetMethodID(type, "count", "()I");
        pull = env->GetMethodID(type, "pull", "(I)Z");
        pullResult = env->GetMethodID(type, "pullResult", "(I)I");
        state = env->GetMethodID(type, "state", "(I)I");
        name = env->GetMethodID(type, "name", "(I)Ljava/lang/String;");
        notice = env->GetMethodID(type, "notice", "()I");
        setupMessage = env->GetMethodID(type, "setupMessage", "()Ljava/lang/String;");
        noticeMessage = env->GetMethodID(type, "noticeMessage", "()Ljava/lang/String;");
        anchor = env->GetMethodID(type, "anchor", "(I)Ljava/lang/String;");
        save = env->GetMethodID(type, "save", "(ILjava/lang/String;)Z");
        identify = env->GetMethodID(type, "identify", "(I)V");
        change = env->GetMethodID(type, "change", "([II)V");
        colorable = env->GetMethodID(type, "colorable", "(I)Z");
        hidden = env->GetMethodID(type, "hidden", "(I)Z");
        setHidden = env->GetMethodID(type, "setHidden", "(IZ)V");
        label = env->GetMethodID(type, "label", "(Ljava/lang/String;Z)Landroid/graphics/Bitmap;");
    }
    ~LumosAR() {
        if (session)
            xrDestroySession(session);
        if (instance)
            xrDestroyInstance(instance);
        if (display != EGL_NO_DISPLAY) {
            eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
            if (context != EGL_NO_CONTEXT)
                eglDestroyContext(display, context);
            if (pbuffer != EGL_NO_SURFACE)
                eglDestroySurface(display, pbuffer);
            eglTerminate(display);
        }
    }
    void init() {
        JavaVM* vm = nullptr;
        env->GetJavaVM(&vm);
        XrLoaderInitInfoAndroidKHR loader{XR_TYPE_LOADER_INIT_INFO_ANDROID_KHR};
        loader.applicationVM = vm;
        loader.applicationContext = activity;
        XR(extension<PFN_xrInitializeLoaderKHR>(XR_NULL_HANDLE, "xrInitializeLoaderKHR")(
            reinterpret_cast<XrLoaderInitInfoBaseHeaderKHR*>(&loader)));
        XrInstanceCreateInfoAndroidKHR android{XR_TYPE_INSTANCE_CREATE_INFO_ANDROID_KHR};
        android.applicationVM = vm;
        android.applicationActivity = activity;
        const char* exts[] = {
            "XR_KHR_android_create_instance", "XR_KHR_opengl_es_enable",   "XR_EXT_hand_tracking",
            "XR_FB_hand_tracking_aim",        "XR_FB_passthrough",         "XR_FB_spatial_entity",
            "XR_FB_spatial_entity_storage",   "XR_FB_spatial_entity_query"};
        XrInstanceCreateInfo app{XR_TYPE_INSTANCE_CREATE_INFO, &android};
        std::snprintf(app.applicationInfo.applicationName, XR_MAX_APPLICATION_NAME_SIZE, "Lumos AR");
        app.applicationInfo.apiVersion = XR_MAKE_VERSION(1, 0, 0);
        app.enabledExtensionCount = sizeof(exts) / sizeof(exts[0]);
        app.enabledExtensionNames = exts;
        XR(xrCreateInstance(&app, &instance));
        XrSystemGetInfo sys{XR_TYPE_SYSTEM_GET_INFO};
        sys.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
        XR(xrGetSystem(instance, &sys, &system));
        XrGraphicsRequirementsOpenGLESKHR req{XR_TYPE_GRAPHICS_REQUIREMENTS_OPENGL_ES_KHR};
        XR(extension<PFN_xrGetOpenGLESGraphicsRequirementsKHR>(
            instance, "xrGetOpenGLESGraphicsRequirementsKHR")(instance, system, &req));

        display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
        if (!eglInitialize(display, nullptr, nullptr))
            throw std::runtime_error("eglInitialize");
        EGLint attrs[] = {EGL_RENDERABLE_TYPE,
                          EGL_OPENGL_ES3_BIT,
                          EGL_SURFACE_TYPE,
                          EGL_PBUFFER_BIT | EGL_WINDOW_BIT,
                          EGL_RED_SIZE,
                          8,
                          EGL_GREEN_SIZE,
                          8,
                          EGL_BLUE_SIZE,
                          8,
                          EGL_ALPHA_SIZE,
                          8,
                          EGL_SAMPLES,
                          0,
                          EGL_NONE};
        EGLint count = 0;
        EGLConfig config = nullptr;
        if (!eglChooseConfig(display, attrs, &config, 1, &count) || !count)
            throw std::runtime_error("eglChooseConfig");
        EGLint version[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE},
               size[] = {EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE};
        context = eglCreateContext(display, config, EGL_NO_CONTEXT, version);
        pbuffer = eglCreatePbufferSurface(display, config, size);
        if (!eglMakeCurrent(display, pbuffer, pbuffer, context))
            throw std::runtime_error("eglMakeCurrent");
        XrGraphicsBindingOpenGLESAndroidKHR gl{XR_TYPE_GRAPHICS_BINDING_OPENGL_ES_ANDROID_KHR};
        gl.display = display;
        gl.config = config;
        gl.context = context;
        XrSessionCreateInfo sessionInfo{XR_TYPE_SESSION_CREATE_INFO, &gl};
        sessionInfo.systemId = system;
        XR(xrCreateSession(instance, &sessionInfo, &session));
        XrReferenceSpaceCreateInfo space{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
        space.poseInReferenceSpace = identity;
        space.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
        XR(xrCreateReferenceSpace(session, &space, &local));
        space.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;
        XR(xrCreateReferenceSpace(session, &space, &view));
        XrPassthroughCreateInfoFB info{XR_TYPE_PASSTHROUGH_CREATE_INFO_FB};
        info.flags = XR_PASSTHROUGH_IS_RUNNING_AT_CREATION_BIT_FB;
        XR(FN(xrCreatePassthroughFB)(session, &info, &pass));
        XrPassthroughLayerCreateInfoFB li{XR_TYPE_PASSTHROUGH_LAYER_CREATE_INFO_FB};
        li.passthrough = pass;
        li.flags = info.flags;
        li.purpose = XR_PASSTHROUGH_LAYER_PURPOSE_RECONSTRUCTION_FB;
        XR(FN(xrCreatePassthroughLayerFB)(session, &li, &layer));
        locateJoints = FN(xrLocateHandJointsEXT);
        uint32_t n = 0;
        XrViewConfigurationView views[2] = {{XR_TYPE_VIEW_CONFIGURATION_VIEW},
                                            {XR_TYPE_VIEW_CONFIGURATION_VIEW}};
        XR(xrEnumerateViewConfigurationViews(instance, system, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 2,
                                             &n, views));
        for (int i = 0; i < 2; i++) {
            XrHandTrackerCreateInfoEXT h{XR_TYPE_HAND_TRACKER_CREATE_INFO_EXT};
            h.hand = i ? XR_HAND_RIGHT_EXT : XR_HAND_LEFT_EXT;
            h.handJointSet = XR_HAND_JOINT_SET_DEFAULT_EXT;
            XR(FN(xrCreateHandTrackerEXT)(session, &h, &trackers[i]));
            auto& eye = eyes[i];
            XrSwapchainCreateInfo sc{XR_TYPE_SWAPCHAIN_CREATE_INFO};
            sc.width = eye.w = views[i].recommendedImageRectWidth;
            sc.height = eye.h = views[i].recommendedImageRectHeight;
            sc.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
            sc.format = GL_SRGB8_ALPHA8;
            sc.arraySize = sc.sampleCount = sc.faceCount = sc.mipCount = 1;
            XR(xrCreateSwapchain(session, &sc, &eye.chain));
            XR(xrEnumerateSwapchainImages(eye.chain, 0, &n, nullptr));
            eye.images.resize(n, {XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_ES_KHR});
            XR(xrEnumerateSwapchainImages(eye.chain, n, &n, (XrSwapchainImageBaseHeader*)eye.images.data()));
        }
        draw.init();
        anchors.instance = instance;
        anchors.session = session;
        anchors.local = local;
        anchors.remember = [&](int i, std::string id) {
            jstring s = env->NewStringUTF(id.c_str());
            bool ok = env->CallBooleanMethod(activity, save, i, s);
            env->DeleteLocalRef(s);
            return ok;
        };
        anchors.done = [&](bool ok) {
            if (ok) {
                savedAt = t;
                if (scan.active()) nextScan();
            } else {
                saved = -1;
                errorUntil = t + 3;
                if (scan.active()) scan.phase = LightScan::Preview;
            }
        };
    }
    void events() {
        for (;;) {
            XrEventDataBuffer event{XR_TYPE_EVENT_DATA_BUFFER};
            auto result = xrPollEvent(instance, &event);
            if (result == XR_EVENT_UNAVAILABLE)
                return;
            check(result, "xrPollEvent");
            anchors.event(event);
            if (event.type == XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING && scan.active()
                && scan.phase != LightScan::Saving)
                scan.phase = LightScan::First;
            if (event.type == XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING) {
                quit = true;
                return;
            }
            if (event.type != XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED)
                continue;
            auto state = reinterpret_cast<XrEventDataSessionStateChanged*>(&event)->state;
            focused = state == XR_SESSION_STATE_FOCUSED;
            if (state == XR_SESSION_STATE_READY) {
                XrSessionBeginInfo begin{XR_TYPE_SESSION_BEGIN_INFO};
                begin.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
                XR(xrBeginSession(session, &begin));
                active = true;
            }
            if (!focused)
                cancel();
            if (state == XR_SESSION_STATE_STOPPING) {
                XR(xrEndSession(session));
                active = false;
            }
            if (state == XR_SESSION_STATE_EXITING || state == XR_SESSION_STATE_LOSS_PENDING)
                quit = true;
        }
    }
    void stopSample() {
        if (sampling) env->CallObjectMethod(activity, sample, JNI_FALSE);
        sampling = false;
        pipette = {};
        cameraRead = -1;
        patch[side * side / 2] = 0;
    }
    void cancel() {
        if (scene.running) env->CallIntMethod(activity, listen, -1);
        scene = {};
        stopSample();
        if (scan.active()) env->CallVoidMethod(activity, identify, -1);
        scan = {};
        gesture.reset();
        editor.cancel();
        pocket = {};
        modePinch = {};
        hands.pose[0] = hands.pose[1] = {};
        flight = {};
        burst = {};
        afterglow = {};
        aimArc = {};
        sound.pitch = -1;
    }
    Hand track(int i, XrTime time) {
        XrHandJointsLocateInfoEXT info{XR_TYPE_HAND_JOINTS_LOCATE_INFO_EXT};
        info.baseSpace = local;
        info.time = time;
        XrHandJointLocationEXT loc[XR_HAND_JOINT_COUNT_EXT]{};
        XrHandTrackingAimStateFB aim{XR_TYPE_HAND_TRACKING_AIM_STATE_FB};
        XrHandJointLocationsEXT result{XR_TYPE_HAND_JOINT_LOCATIONS_EXT, &aim};
        result.jointCount = XR_HAND_JOINT_COUNT_EXT;
        result.jointLocations = loc;
        if (locateJoints(trackers[i], &info, &result) != XR_SUCCESS || !result.isActive)
            return {};
        V joints[XR_HAND_JOINT_COUNT_EXT]{};
        float radii[XR_HAND_JOINT_COUNT_EXT]{};
        for (int j = 0; j < XR_HAND_JOINT_COUNT_EXT; j++) {
            if (!(loc[j].locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT))
                continue;
            joints[j] = pos(loc[j].pose);
            radii[j] = std::clamp(loc[j].radius, .006f, j == 1 ? .032f : .018f);
        }
        if (!radii[0])
            return {};
        if (!(loc[0].locationFlags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT) ||
            !(loc[0].locationFlags & XR_SPACE_LOCATION_POSITION_TRACKED_BIT))
            return {};
        V normal = rotate(loc[0].pose, {0, -1, 0});
        draw.mask.add(joints, radii, normal);
        if (aim.status & XR_HAND_TRACKING_AIM_SYSTEM_GESTURE_BIT_FB)
            return {};
        for (int j : {5, 7, 10, 15, 20, 22, 25})
            if (!radii[j])
                return {};
        Hand h = recognize(joints, normal, hands.pose[i].pinch);
        if (i == hands.primaryIndex() && !gesture.held && t - poseLogged > .25f) {
            float w = std::clamp((joints[7] - joints[22]).length(), .055f, .095f);
            auto r = [&](int a, int b) { return (joints[a] - joints[b]).length() / w; };
            if (r(10, 0) > 1.2f) {
                poseLogged = t;
                LOG_INFO("L pose: index=%.2f middle=%.2f ring=%.2f little=%.2f thumbBase=%.2f thumbTip=%.2f "
                         "l=%d pinch=%d fist=%d", r(10, 0), r(15, 0), r(20, 0), r(25, 0), r(5, 7), r(5, 10),
                         h.lshape, h.pinch, h.fist);
            }
        }
        if (aim.status & XR_HAND_TRACKING_AIM_VALID_BIT_FB) {
            if ((!h.fist || (!setup && i != hands.primaryIndex())) &&
                (aim.status & XR_HAND_TRACKING_AIM_INDEX_PINCHING_BIT_FB)) {
                h.pinch = true;
                h.fist = false;
                h.lshape = false;
            }
            h.ray = rotate(aim.aimPose, {0, 0, -1});
            h.origin = pos(aim.aimPose);
        } else {
            h.ray = (h.tip - head).unit();
            h.origin = h.tip;
        }
        if (hands.pose[i].valid) {
            h.ray = mix(hands.pose[i].ray, h.ray, .26f).unit();
            h.normal = mix(hands.pose[i].normal, h.normal, .42f).unit();
            if (h.knuckles.length() > .8f && hands.pose[i].knuckles.length() > .8f)
                h.knuckles = mix(hands.pose[i].knuckles, h.knuckles, .42f).unit();
        }
        return h;
    }
    std::string read(jmethodID method, int index) {
        jstring s = (jstring)env->CallObjectMethod(activity, method, index);
        const char* data = env->GetStringUTFChars(s, nullptr);
        std::string result = data;
        env->ReleaseStringUTFChars(s, data);
        env->DeleteLocalRef(s);
        return result;
    }
    void sync() {
        if (t - lastSync < .16f)
            return;
        lastSync = t;
        homeStatus = env->CallIntMethod(activity, notice);
        if (lights.empty()) {
            int n = env->CallIntMethod(activity, count);
            if (!n)
                return;
            lights.resize(n);
            for (int i = 0; i < n; i++) {
                names.push_back(read(name, i));
                lights[i].colorable = env->CallBooleanMethod(activity, colorable, i);
                lights[i].hidden = env->CallBooleanMethod(activity, hidden, i);
                anchors.slots.push_back({read(anchor, i)});
            }
        }
        for (int i = 0; i < (int)lights.size(); i++) {
            lights[i].rgb = env->CallIntMethod(activity, state, i);
            lights[i].level = env->CallIntMethod(activity, level, i);
        }
    }
    void statusIcon(Draw::Icon icon) {
        draw.icon(head + forward * .83f - up * .23f, head, .031f, icon,
                  icon == Draw::Pending ? 0x8dffde : 0xff9a67);
    }
    void drawSetupHint() {
        jstring s=(jstring)env->CallObjectMethod(activity,setupMessage);
        if(!s)return;
        const char* chars=env->GetStringUTFChars(s,nullptr);
        std::string message=chars?chars:"";
        if(chars)env->ReleaseStringUTFChars(s,chars);
        env->DeleteLocalRef(s);
        if(message.empty())return;
        V center=head+forward*.86f-up*.21f;
        auto axes=facing(center,head);
        int kind=draw.caption(env,activity,label,message,true);
        draw.quad(center,axes.right*.34f,axes.up*.075f,0xffffff,.96f,kind);
    }
    void drawStatusHint() {
        if (homeStatus == 0 && t >= errorUntil) return;
        std::string message;
        if (t < errorUntil)
            message="No se pudo guardar la ubicación de esta bombita. Intentá de nuevo.";
        else {
            jstring s=(jstring)env->CallObjectMethod(activity,noticeMessage);
            if (!s) return;
            const char* chars=env->GetStringUTFChars(s,nullptr);
            message=chars?chars:"";
            if(chars)env->ReleaseStringUTFChars(s,chars);
            env->DeleteLocalRef(s);
        }
        if (message.empty()) return;
        panel(message, setup ? .20f : -.21f);
    }
    void panel(const std::string& text, float height) {
        V center = head + forward * .86f + up * height;
        int kind = draw.caption(env, activity, label, text, true);
        draw.quad(center, right * .34f, up * .075f, 0xffffff, .96f, kind);
    }
    void drawMappingHint() {
        int placed = std::count_if(lights.begin(), lights.end(), [](const Light& l) { return l.placed; });
        if (anchors.pending >= 0)
            panel("Guardando ubicación…", -.21f);
        else if (anchors.restorePending)
            panel("Buscando las ubicaciones guardadas…", -.21f);
        else {
            char text[160];
            snprintf(text, sizeof(text), "%d/%d guardadas · %d localizadas\nCerrá el puño %s para escanear.",
                     anchors.savedCount(), (int)lights.size(), placed, hands.primaryIndex() ? "derecho" : "izquierdo");
            panel(text, -.21f);
        }
    }
    void nextScan() {
        editor.cancel();
        pocket = {};
        modePinch = {};
        scan.advance(t, lights);
        env->CallVoidMethod(activity, identify, scan.index);
    }
    void scanLight(XrTime time) {
        const auto& hand = hands.primary();
        if (scan.phase != LightScan::Saving) {
            if (scan.skip(t, hands.secondary())) {
                nextScan();
                return;
            }
            if (scan.phase != LightScan::First && LightScan::held(t, hand, scan.holdSince)) {
                scan = LightScan{LightScan::First, scan.index};
                env->CallVoidMethod(activity, identify, scan.index);
            }
            if (scan.step(t, hand, head, forward)) {
                saved = scan.index;
                editor.preview = scan.point;
                anchors.place(saved, scan.point, time);
            }
        }
        std::string hint = names[scan.index] + "\n";
        if (scan.phase == LightScan::Saving) {
            hint += "Guardando ubicación…";
        } else if (scan.phase == LightScan::Preview) {
            draw.sprite(scan.point, .026f * (scan.point - head).length(), 0x95ffe1, 1, 2);
            hint += "Pellizcá para guardar o cerrá el puño para repetir.";
        } else {
            bool move = scan.phase == LightScan::Second && scan.baseline(head) < .35f;
            V center = head + forward * 2;
            draw.sprite(center, .028f, move ? 0xffba3d : 0x95ffe1, 1, 2);
            draw.sprite(center, .005f, 0xffffff);
            if (scan.phase == LightScan::First)
                hint += "Centrá la bombita en el aro y pellizcá.";
            else if (move)
                hint += "Movete medio metro hacia un costado.";
            else if (t < scan.retryUntil)
                hint += "Probá desde más al costado. Centrá y pellizcá.";
            else
                hint += "Centrá la misma bombita y volvé a pellizcar.";
        }
        panel(hint, -.17f);
        if (scan.phase != LightScan::Saving && homeStatus == 0 && t >= errorUntil)
            panel(hands.primaryIndex() ? "Puño izquierdo para omitir" : "Puño derecho para omitir", .20f);
    }
    void drawGestureHint() {
        std::string message;
        if (gesture.fusion.holding()) {
            if (gesture.fusion.merging)
                message = "Mezclando los colores…";
            else
                message = gesture.fusion.preview
                    ? "Listo: uní pulgar e índice de cada mano a la vez."
                    : "Acercá los dos orbes hasta que diga Listo.";
        }
        if (message.empty()) return;
        V center=head+forward*.86f-up*.21f;
        auto axes=facing(center,head);
        int kind=draw.caption(env,activity,label,message,true);
        draw.quad(center,axes.right*.34f,axes.up*.075f,0xffffff,.96f,kind);
    }
    void store(int i, bool value) {
        lights[i].hidden = value;
        env->CallVoidMethod(activity, setHidden, i, value);
        saved = value ? -1 : i;
        savedAt = t;
        pocket = {};
        editor.cancel();
    }
    void drawPocket() {
        for (int i = 0; i < (int)pocket.slots.size(); i++) {
            auto slot = pocket.slots[i];
            bool hot = i == pocket.hover;
            bool empty = slot.lamp < 0;
            V p = slot.pos;
            auto axes = facing(p, head);
            draw.quad(p, axes.right * .032f, axes.up * .032f, 0x102033, .82f, 3);
            draw.quad(p, axes.right * .033f, axes.up * .033f,
                      hot     ? 0xffffff
                      : empty ? 0x8dffde
                              : 0x9cadc9,
                      hot ? 1 : .75f, 2);
            if (empty) {
                for (auto axis : {axes.up, axes.right})
                    draw.quad(p, axis * .012f, axes.normal.cross(axis) * .0018f, 0x8dffde, 1, 0);
            } else {
                int rgb = lights[slot.lamp].rgb;
                draw.firefly(p, .011f, rgb > 0 ? rgb : 0xcddfff, 1, i, false);
                if (hot) {
                    int kind = draw.caption(env, activity, label, names[slot.lamp], true);
                    draw.quad(p + axes.up * .046f, axes.right * .074f, axes.up * .016f, 0xffffff, 1, kind);
                }
            }
        }
    }
    void edit(XrTime time) {
        const Hand& hand = hands.primary();
        if (scan.active()) {
            scanLight(time);
            return;
        }
        if (!anchors.restorePending && anchors.pending < 0 && editor.grab < 0 &&
            LightScan::held(t, hand, scan.holdSince)) {
            nextScan();
            return;
        }
        bool dragging = editor.grab >= 0;
        bool wasOver = dragging && pocket.hover >= 0;
        int restore = pocket.step(hand, hands.secondary(), head, lights, dragging, hands.mirror());
        bool over = dragging && pocket.hover >= 0;
        if (restore >= 0 && anchors.pending < 0) {
            modePinch = {};
            store(restore, false);
        } else if (wasOver && !over && (!hand.pinch || pocket.slots.empty()))
            editor.cancel();
        else if (over && !hand.pinch)
            store(editor.grab, true);
        else {
            int drop = editor.step(t, hand, head, lights,
                                  anchors.restorePending || anchors.pending >= 0 || (!dragging && pocket.hover >= 0));
            if (drop >= 0) {
                saved = drop;
                anchors.place(drop, editor.preview, time);
            }
        }
        drawMappingHint();
        for (int i = 0; i < (int)lights.size(); i++) {
            auto& lamp = lights[i];
            if (lamp.hidden)
                continue;
            bool grabbed = editor.grab == i;
            bool pending = anchors.pending == i;
            bool hot = editor.hover == i || grabbed;
            bool fresh = saved == i && t - savedAt < .6f;
            V p = grabbed || pending ? editor.preview : editor.point(i, lights);
            if (grabbed && over)
                p = pocket.slots[pocket.hover].pos;
            Nameplate plate(p, head);
            float scale = plate.scale;
            float alpha = editor.grab >= 0 && !grabbed ? .28f : 1;
            int color = lamp.rgb > 0 ? lamp.rgb : lamp.rgb == -1 ? 0xff796d : 0xcddfff;
            if (lamp.rgb > 0)
                draw.firefly(p, .012f * scale, color, alpha, i, false);
            if (pending || lamp.rgb == -2)
                draw.icon(p, head, .024f * scale, Draw::Pending, 0x95ffe1);
            else if (lamp.rgb == -1)
                draw.icon(p, head, .024f * scale, Draw::Offline, 0xff9268);
            else
                draw.sprite(p, (hot ? .036f : .025f) * scale, hot ? 0x8dffde : color, alpha, 2);
            if (fresh) {
                float k = (t - savedAt) / .6f;
                draw.sprite(p, (.026f + .046f * k) * scale, 0x95ffe1, 1 - k, 2);
            }
            if (hot || fresh) {
                int kind = draw.caption(env, activity, label, names[i], true);
                draw.quad(plate.center, plate.axes.right * (.119f * scale), plate.axes.up * (.026f * scale),
                          0xffffff, alpha, kind);
            }
            if (hot && hand.valid && !over) {
                draw.rayA = hand.tip;
                draw.rayB = p;
                draw.line(hand.tip, p, .002f, 0x89ffdb, grabbed ? .76f : .46f, 6);
            }
        }
        if (pocket.hover < 0 && hand.valid && editor.hover < 0 && editor.grab < 0 && anchors.pending < 0) {
            V cursor = hand.origin + hand.ray * .38f;
            draw.rayA = hand.tip;
            draw.rayB = cursor + hand.ray * .12f;
            draw.line(hand.tip, cursor, .0015f, 0xa7ffeb, .48f, 6);
            draw.sprite(cursor, .009f, 0x94ffde);
        }
        drawPocket();
    }
    void sendColor(const std::vector<jint>& targets, int color) {
        LOG_INFO("Sending color %06x to %zu physical bulb(s)", color, targets.size());
        auto indices = env->NewIntArray(targets.size());
        env->SetIntArrayRegion(indices, 0, targets.size(), targets.data());
        env->CallVoidMethod(activity, change, indices, color);
        env->DeleteLocalRef(indices);
        for (int i : targets)
            lights[i].rgb = -2;
    }
    bool dropper(const Hand& hand) {
        bool available = hand.valid && !hand.fist && !gesture.fusion.holding() && !gesture.stretch.active &&
                         !gesture.palette.nearby && !flight.receiving(t) && (sampling || !hand.pinch);
        V center = head + forward * .79f;
        bool fresh = sampling && patch[side * side / 2] > 0 && t - cameraRead < .1f;
        auto step = pipette.step(t, hand, available, fresh);
        if (step == DropperGesture::None) return false;
        if (step != DropperGesture::Sampling) {
            if (step == DropperGesture::Capture) {
                gesture.pickSample(t, hand, head, center, patch[side * side / 2]);
                // The shutter pinch must not start a brush stroke or a mode toggle.
                gesture.pinching = true;
                modePinch = {};
            }
            stopSample();
            return true;
        }
        if (!sampling) {
            // A color already in the hand stays there until a new one is taken.
            gesture.brush = {};
            gesture.dimmer = {};
            gesture.target = -1;
            modePinch = {};
            aimArc = {};
            sampling = true;
        }
        if (t - cameraRead >= .045f) {
            cameraRead = t;
            auto pixels = (jintArray)env->CallObjectMethod(activity, sample, JNI_TRUE);
            patch[side * side / 2] = 0;
            if (pixels) {
                if (env->GetArrayLength(pixels) == side * side)
                    env->GetIntArrayRegion(pixels, 0, side * side, patch);
                env->DeleteLocalRef(pixels);
            }
        }
        int color = patch[side * side / 2];
        if (!color) {
            draw.icon(center, head, .023f, Draw::Pending, 0x8dffde);
            return true;
        }
        // Show the actual camera crop so camera-to-eye parallax cannot move the sampled pixel.
        constexpr int half = side / 2;
        constexpr float cell = .153f / side;
        for (int y = -half; y <= half; y++)
            for (int x = -half; x <= half; x++)
                if (x*x + y*y <= half * half)
                    draw.quad(center + right * (cell*x) - up * (cell*y), right * (cell*.51f),
                              up * (cell*.51f), patch[(y+half)*side+x+half], 1, 0);
        draw.sprite(center, .088f, color, 1, 2);
        draw.sprite(center, .010f, 0x101320, 1, 2);
        draw.sprite(center, .008f, 0xffffff, 1, 2);
        draw.sprite(center - up * .104f, .021f, color, 1, 3);
        draw.firefly(hand.tip + up * .035f, .012f, color, 1, t);
        panel("Juntá pulgar e índice para tomar el color", -.19f);
        return true;
    }
    void endScene(bool apply) {
        if (apply) {
            for (int i = 0; i < (int)scene.colors.size(); ++i)
                if (scene.colors[i] > 0) sendColor({i}, scene.colors[i]);
        }
        env->CallIntMethod(activity, listen, apply ? -2 : -1);
        scene = {};
        scene.latched = true;
        modePinch = {};
        gesture.pinching = hands.primary().pinch;
    }

    bool sceneMode() {
        const auto& h = hands.primary();
        bool empty = !gesture.held && gesture.phase == Gesture::Idle && !gesture.stretch.active &&
                     !sampling && !h.lshape && !h.pinch && !h.fist && !flight.receiving(t);
        if (!scene.running) {
            if (!scene.start(t, hands, head, empty)) return false;
            scene.running = env->CallIntMethod(activity, listen, 1) > 0;
            if (!scene.running) return false;
            gesture.reset();
            modePinch = {};
            aimArc = {};
        }
        int status = env->CallIntMethod(activity, listen, 0);
        if (!status) {
            endScene(false);
            return true;
        }
        if (status == 3 && scene.preview < 0) {
            std::vector<jint> order;
            for (int i = 0; i < (int)lights.size(); i++)
                if (SceneGesture::available(lights[i])) order.push_back(i);
            std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
                return lights[a].pos.dot(right) < lights[b].pos.dot(right);
            });
            auto indices = env->NewIntArray(order.size());
            if (!order.empty()) env->SetIntArrayRegion(indices, 0, order.size(), order.data());
            auto colors = (jintArray)env->CallObjectMethod(activity, plan, indices);
            env->DeleteLocalRef(indices);
            if (colors && env->GetArrayLength(colors) == (int)lights.size()) {
                scene.colors.resize(lights.size());
                env->GetIntArrayRegion(colors, 0, lights.size(), scene.colors.data());
                scene.preview = t;
            }
            if (colors) env->DeleteLocalRef(colors);
            if (scene.preview < 0) {
                endScene(false);
                return true;
            }
        }
        auto choice = scene.choose(t, hands, head, lights);
        if (choice != SceneGesture::Wait) {
            endScene(choice == SceneGesture::Confirm);
            return true;
        }
        if (status != 3) {
            const char* message = status == 1 ? "Preparando la voz…" :
                                  status == 2 ? "Te escucho… Pedí un ambiente." :
                                  status == 4 ? "Transcribiendo…" : "Creando el ambiente…";
            panel(message, -.16f);
            return true;
        }
        int n = 0;
        for (int color : scene.colors) if (color > 0) ++n;
        int slot = 0;
        for (int i = 0; i < (int)lights.size(); i++) {
            int color = scene.colors[i];
            if (color <= 0) continue;
            V p = lights[i].pos;
            float width = std::clamp((p-head).length()*.033f, .035f, .15f);
            draw.sprite(p, width * 1.35f, color, 1, 2);
            draw.firefly(p, width*.43f, color, 1, i*1.3f);
            V swatch = head + forward*.86f - up*.07f + right*((slot++ - (n-1)*.5f)*std::min(.042f,.50f/n));
            draw.sprite(swatch, std::min(.018f,.22f/n), color, 1, 3);
        }
        std::string info = std::to_string(n) + (n == 1 ? " luz" : " luces") + " · Uní pulgar e índice\n";
        panel(info + (hands.primaryIndex() ? "Derecha para aplicar · Izquierda para cancelar"
                                          : "Izquierda para aplicar · Derecha para cancelar"), -.17f);
        return true;
    }
    void play() {
        const auto& primary = hands.primary();
        if (sceneMode() || dropper(primary)) return;
        V launch = gesture.held ? gesture.orb.pos : primary.pos;
        if (flight.waiting() && flight.failedAt < 0) {
            int color = env->CallIntMethod(activity, pullResult, flight.index);
            if (color > 0) {
                gesture.held = gesture.orb.gathering.color = flight.color = color;
                flight.signal(t, 0);
            } else if (color != -2) {
                flight.signal(t, -1);
            }
        }
        if (flight.failedAt >= 0 && t - flight.failedAt >= .16f) {
            gesture.cancelCatch();
            flight = {};
        }
        V velocity = gesture.orb.velocity;
        int previousTarget=gesture.target;
        Action cmd = gesture.step(t, hands, head, forward, lights, flight.receiving(t));
        if (gesture.target != previousTarget && gesture.target >= 0)
            LOG_INFO("Aim selected physical bulb: %s", names[gesture.target].c_str());
        drawGestureHint();
        if (cmd.index == Action::Dim)
            env->CallVoidMethod(activity, dim, cmd.lamp, cmd.value);
        if (cmd.index == Action::Paint) {
            sendColor({cmd.lamp}, cmd.value);
            flight = {t, cmd.origin, cmd.value, cmd.lamp, true};
            flightSeed = t;
        }
        const auto& brush = gesture.brush;
        if (brush.active(t)) {
            modePinch = {};
            V tip = primary.tip + primary.knuckles * .035f;
            draw.firefly(tip, .012f, gesture.held, 1, t);
            V end = brush.lamp >= 0 ? lights[brush.lamp].pos : tip + primary.knuckles * .32f;
            draw.line(tip, end, .003f, gesture.held, .85f, 4);
            draw.sprite(end, brush.lamp >= 0 ? .044f : .009f, gesture.held, .93f, 2);
        }
        const auto& d = gesture.dimmer;
        if (d.lamp >= 0 && t - d.since > .10f) {
            if (d.active) modePinch = {};
            const auto& l = lights[d.lamp];
            float size = std::clamp((l.pos - head).length() * .032f, .035f, .14f);
            draw.sprite(l.pos, size, l.rgb, .85f, 2);
            V base = primary.tip + right * (hands.primaryIndex() ? -.06f : .06f) - up * .055f;
            for (int k = 0; k < 20; ++k)
                draw.sprite(base + up * (.006f*k), .0032f, k*5 < d.value ? l.rgb : 0x686878, .95f, 3);
            draw.sprite(base + up * (.00114f*d.value), .006f, 0xffffff, 1, 3);
        }
        if (primary.pinch && gesture.pickedAt == t)
            modePinch = {};
        if (cmd.index == Action::Shed)
            afterglow = {cmd.origin, velocity, cmd.value, t, t};
        if (afterglow.color && t - afterglow.start < .6f) {
            float strength = afterglow.step(t, primary);
            draw.firefly(afterglow.position, .021f * sqrtf(strength), afterglow.color, strength, 1.2f);
        }
        if (gesture.palette.nearby || !primary.valid)
            aimArc = {};
        if (flight.receiving(t) && !gesture.held)
            flight = {};
        auto& palette = gesture.palette;
        for (int i = 0; i < paletteSize; i++) {
            float glow = palette.glow[i];
            if (glow < .002f)
                continue;
            float radius = .012f * Config::paletteScale * palette.scale[i] * (1 + .45f * palette.focus[i]);
            draw.firefly(palette.position[i], radius, colors[i], glow, i * 2.39f);
            if (palette.focus[i] > .02f)
                draw.sprite(palette.position[i], .028f * Config::paletteScale, 0xffffff, palette.focus[i], 2);
        }
        auto& stretch = gesture.stretch;
        sound.pitch = stretch.active && (!stretch.absorbing || stretch.tension > 0) ? stretch.tension : -1;
        if (stretch.active) {
            modePinch = {};
            aimArc = {};
            if (stretch.absorbing) {
                if (stretch.tension <= 0)
                    return;
                float reach = smooth(stretch.tension / .35f);
                for (int i = 0; i < (int)lights.size(); ++i) {
                    const auto& lamp = lights[i];
                    if (Stretch::lit(lamp))
                        draw.arc(lamp.pos, stretch.center, lamp.rgb, t, stretch.started + i * 2.4f, -1,
                                 .2f + .8f * stretch.tension, 1 - reach, -1, {}, reach);
                }
            }
            draw.stretched(stretch, stretch.origin, stretch.absorbing ? blackHole : gesture.held);
            return;
        }
        if (cmd.index == Action::Burst) {
            burst = {cmd.origin, t, cmd.value, {}};
            bool absorb = cmd.value == blackHole;
            std::vector<jint> targets;
            for (int i = 0; i < (int)lights.size(); i++) {
                if (!(absorb ? Stretch::lit(lights[i]) : Stretch::eligible(lights[i])))
                    continue;
                targets.push_back(i);
                burst.ends.push_back({lights[i].pos, lights[i].rgb, cmd.seed + i * 2.4f});
            }
            sendColor(targets, absorb ? 0 : cmd.value);
            LOG_INFO("Room burst selected %zu bulb(s)", targets.size());
            sound.pop = true;
            flight = {};
        } else if (cmd.index >= 0) {
            auto& lamp = lights[cmd.index];
            flightSeed = aimArc.seed;
            flight = {t, cmd.value ? launch : lamp.pos, cmd.value ? cmd.value : lamp.rgb, cmd.index,
                      cmd.value != 0};
            if (flight.giving) {
                sendColor({cmd.index}, cmd.value);
            } else {
                flight.tension = 1;
                if (env->CallBooleanMethod(activity, pull, cmd.index)) {
                    LOG_INFO("Robbing light from %s", names[cmd.index].c_str());
                    lamp.rgb = -2;
                } else {
                    flight.signal(t, -1);
                }
            }
        }
        gesture.gather(t, primary, head, flight);
        auto& orb = gesture.orb;
        auto& gathering = orb.gathering;
        float strength = flight.waiting() ? 1 : gesture.attraction;
        float dust = flow.advance(t, strength);
        float wave = (t - burst.time) / .52f;
        if (wave < 1.45f && burst.color) {
            bool absorb = burst.color == blackHole;
            for (const auto& end : burst.ends) {
                if (absorb) {
                    draw.arc(end.pos, burst.center, end.color, t, end.seed, wave);
                } else {
                    draw.arc(burst.center, end.pos, burst.color, t, end.seed, wave);
                    if (wave > 1)
                        draw.sprite(end.pos, .025f + .23f * (wave - 1), burst.color,
                                    1 - smooth((wave - 1) / .4f), 2);
                }
            }
            if (absorb) {
                float collapse = smooth((wave - .76f) / .33f);
                draw.firefly(burst.center, .15f * (1 - collapse), blackHole, 1 - collapse, 0);
            } else {
                float k = smooth(wave / .41f);
                draw.pollen(burst.center, .15f * (1 - k), burst.color, 1 - k, 1.2f);
                draw.sprite(burst.center, .16f + .15f * k, burst.color, 1 - k, 2);
                draw.scatter(burst.center, burst.color, wave / 1.45f);
            }
        }
        draw.pullIntoOrb = smooth(gathering.glow / .18f);
        V palm = mix(primary.pos, orb.pos, draw.pullIntoOrb);
        V intake = primary.fist ? primary.knuckles : primary.normal;
        float u = flight.progress(t);
        bool flying = u < 1.32f && flight.index >= 0;
        if (flying && (flight.giving || primary.valid)) {
            V end = flight.giving ? lights[flight.index].pos : palm;
            float fade = flight.failedAt < 0 ? 0 : smooth((t - flight.failedAt) / .16f);
            if (!flight.giving && u >= 0 && u < 1)
                draw.arc(flight.start, end, flight.color, t, flightSeed, -1, 1 - u, smooth(u), dust,
                         intake, 1, t - gesture.since);
            draw.arc(flight.start, end, flight.color, t, flightSeed, u, flight.tension, fade, dust,
                     flight.giving ? V{} : intake, flight.waiting() ? aimArc.growth(t) : 1,
                     t - gesture.since);
        }
        if (!primary.valid)
            return;
        if (!flying && gesture.target >= 0 && lights[gesture.target].placed) {
            auto& lamp = lights[gesture.target];
            bool giving = gesture.phase == Gesture::Armed;
            aimArc.step(t, gesture.target, lamp.pos, giving ? gesture.held : lamp.rgb, giving);
            if (!giving) {
                float size = std::clamp((lamp.pos - head).length() * .026f, .025f, .13f);
                float lock = smooth((t - gesture.since) / .18f);
                draw.sprite(lamp.pos, size * (1.35f - .35f * lock - .45f * gesture.attraction),
                            lamp.rgb, .85f * lock, 2);
            }
            draw.arc(giving ? primary.pos : aimArc.end, giving ? aimArc.end : palm, aimArc.color, t,
                     aimArc.seed, -1, gesture.attraction, 0, dust, giving ? V{} : intake,
                     aimArc.growth(t));
        } else if (!flying && aimArc.target >= 0 && t - aimArc.last < .10f &&
                   (gesture.phase == Gesture::Idle || gesture.phase == Gesture::Armed) &&
                   aimArc.giving == (gesture.phase == Gesture::Armed)) {
            draw.arc(aimArc.giving ? primary.pos : aimArc.end, aimArc.giving ? aimArc.end : palm,
                     aimArc.color, t, aimArc.seed, -1, 0, smooth((t - aimArc.last) / .10f), -1,
                     aimArc.giving ? V{} : intake, aimArc.growth(aimArc.last));
        }
        if (!gathering.color && (!gesture.held || flight.waiting()))
            return;
        int color = gesture.held ? gesture.held : gathering.color;
        float open = smooth(orb.openness);
        float catchUp = smooth((t - gesture.pickedAt) / .155f);
        float visible = orb.visibility();
        float scale = gathering.color ? gathering.core : 1.f;
        if (gathering.color && scale < 1)
            draw.palmGlow(palm, color, gathering.glow, visible * (1 - smooth(scale)));
        if (visible > .01f && scale > 0) {
            V p = gathering.color ? palm : mix(gesture.pickedFrom, orb.pos, catchUp);
            float radius = (.009f + .012f * open) * scale;
            draw.firefly(p, radius, color, smooth(scale / .45f) * visible, 1.2f, open > .38f);
        }
        // Keep a faint glow visible through the closed fist.
        V spill = primary.pos + primary.knuckles * .023f + (head - primary.pos).unit() * .041f;
        float lit = gathering.color ? gathering.glow : 1.f;
        draw.sphere(spill, .067f, color, lit * catchUp * (1 - visible) * (.33f + .035f * sinf(t * 5)), 8);
        if (gesture.fusion.holding() && hands.secondary().valid) {
            V other = gesture.fusionOrb.pos;
            bool preview = gesture.fusion.preview;
            bool merging = gesture.fusion.merging;
            float progress = gesture.fusion.progress(t, Config::fusionAnimationSeconds);
            float eased = smooth(progress);
            int mixed = merging
                ? gesture.fusion.animatedColor(t, Config::fusionAnimationSeconds)
                : ColorFusion::mix(gesture.held, gesture.fusion.secondaryColor);
            float shimmer = .65f + .35f * sinf(t * 8);
            V center=gesture.fusion.previewCenter;
            V first=merging?mix(orb.pos,center,eased):orb.pos;
            V second=merging?mix(other,center,eased):other;
            draw.line(first, second, merging ? .003f + .006f * sinf(progress * 3.14159f)
                                              : preview ? .0045f : .002f,
                      merging || preview ? mixed : gesture.fusion.secondaryColor,
                      merging || preview ? .9f : .48f, 17);
            if (!merging) {
                draw.firefly(other, .018f + .004f * shimmer, gesture.fusion.secondaryColor, .95f, 2.7f);
                draw.sphere(other + hands.secondary().normal * .02f, .045f,
                            gesture.fusion.secondaryColor, .22f * shimmer, 8);
            } else {
                float fade = 1.f - eased;
                draw.firefly(first, .018f + .004f * shimmer, mixed, .95f * fade, 2.7f);
                draw.firefly(second, .018f + .004f * shimmer, mixed, .95f * fade, 2.7f);
                float pulse = sinf(progress * 3.14159f);
                draw.firefly(center, .012f + .046f * pulse, mixed, .82f, 1.2f);
                draw.sprite(center, .045f + .055f * pulse, mixed, .75f * fade, 2);
                for (int i=0;i<8;i++) {
                    float angle=t*12.f+i*.785398f;
                    float radius=.075f*fade+.006f;
                    V particle=center+(draw.right*cosf(angle)+draw.up*sinf(angle))*radius;
                    draw.firefly(particle,.005f+.003f*pulse,mixed,.85f,i*2.1f);
                }
            }
            if (preview) {
                draw.sprite(center, .046f + .012f * shimmer, 0xffffff, .8f, 2);
                if (!merging) {
                    for (int i=0;i<5;i++) {
                        float u = fmodf(t * 1.4f + i * .2f, 1.f);
                        V particle = mix(orb.pos, other, u);
                        draw.firefly(particle, .006f + .002f * sinf(t*11+i), mixed,
                                     .55f + .35f * sinf(t*7+i*2), i * 2.4f);
                    }
                }
            }
        }
    }
    void update(XrTime time, XrPosef pose) {
        if (!first)
            first = time;
        float now = float((time - first) * 1e-9);
        if (now - t > .18f)
            cancel();
        t = now;
        draw.begin();
        draw.time = t;
        head = pos(pose);
        forward = rotate(pose, {0, 0, -1});
        draw.right = right = rotate(pose, {1, 0, 0});
        draw.up = up = rotate(pose, {0, 1, 0});
        sync();
        drawSetupHint();
        drawStatusHint();
        if (lights.empty()) {
            statusIcon(homeStatus ? Draw::Offline : Draw::Pending);
            return;
        }
        anchors.locate(time, lights);
        if (!focused)
            return;
        for (int i = 0; i < 2; i++)
            hands.pose[i] = track(i, time);
        bool busy = scene.running || sampling || gesture.stretch.active || flight.receiving(t) || editor.grab >= 0 || anchors.pending >= 0;
        // Rapid captures with the primary hand must never toggle placement.
        bool toggle = scan.active() ? modePinch.left.step(t, hands.secondary(), busy)
                                    : modePinch.step(t, hands, busy);
        if (toggle) {
            stopSample();
            if (scan.active()) env->CallVoidMethod(activity, identify, -1);
            scan = {};
            modePinch = {};
            env->CallVoidMethod(activity, savePrimaryRight, hands.dominant == HandSide::Right);
            setup = !setup;
            gesture.reset();
            editor.cancel();
            pocket = {};
            flight = {};
            burst = {};
            afterglow = {};
            aimArc = {};
            sound.pitch = -1;
            errorUntil = 0;
            if (setup) {
                auto axes = facing(head + forward, head);
                editor.open(head, forward, axes.right, axes.up, lights.size());
            }
        }
        if (setup)
            edit(time);
        else
            play();
    }
    void frame() {
        XrFrameState fs{XR_TYPE_FRAME_STATE};
        XrFrameWaitInfo wait{XR_TYPE_FRAME_WAIT_INFO};
        XR(xrWaitFrame(session, &wait, &fs));
        XrFrameBeginInfo begin{XR_TYPE_FRAME_BEGIN_INFO};
        XR(xrBeginFrame(session, &begin));
        XrCompositionLayerPassthroughFB background{XR_TYPE_COMPOSITION_LAYER_PASSTHROUGH_FB};
        background.layerHandle = layer;
        XrCompositionLayerProjection projection{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
        projection.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
        projection.space = local;
        XrCompositionLayerProjectionView views[2]{};
        projection.viewCount = 2;
        projection.views = views;
        const XrCompositionLayerBaseHeader* layers[] = {(XrCompositionLayerBaseHeader*)&background,
                                                        (XrCompositionLayerBaseHeader*)&projection};
        XrFrameEndInfo end{XR_TYPE_FRAME_END_INFO};
        end.displayTime = fs.predictedDisplayTime;
        end.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
        end.layers = layers;
        if (fs.shouldRender) {
            end.layerCount = 1;
            XrViewLocateInfo li{XR_TYPE_VIEW_LOCATE_INFO};
            li.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
            li.displayTime = end.displayTime;
            li.space = local;
            XrViewState vs{XR_TYPE_VIEW_STATE};
            XrView v[2] = {{XR_TYPE_VIEW}, {XR_TYPE_VIEW}};
            uint32_t n = 0;
            XR(xrLocateViews(session, &li, &vs, 2, &n, v));
            XrSpaceLocation loc{XR_TYPE_SPACE_LOCATION};
            XR(xrLocateSpace(view, local, end.displayTime, &loc));
            if (n == 2 && (vs.viewStateFlags & 3) == 3 && (loc.locationFlags & 3) == 3) {
                update(end.displayTime, loc.pose);
                for (int i = 0; i < 2; i++) {
                    auto& eye = eyes[i];
                    uint32_t index;
                    XrSwapchainImageAcquireInfo ac{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
                    XR(xrAcquireSwapchainImage(eye.chain, &ac, &index));
                    XrSwapchainImageWaitInfo wi{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
                    wi.timeout = XR_INFINITE_DURATION;
                    XR(xrWaitSwapchainImage(eye.chain, &wi));
                    draw.render(eye.images[index].image, eye.w, eye.h, v[i]);
                    XrSwapchainImageReleaseInfo release{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
                    XR(xrReleaseSwapchainImage(eye.chain, &release));
                    views[i].type = XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW;
                    views[i].pose = v[i].pose;
                    views[i].fov = v[i].fov;
                    views[i].subImage = {eye.chain, {{0, 0}, {eye.w, eye.h}}, 0};
                }
                end.layerCount = 2;
            } else
                cancel();
        } else
            cancel();
        XR(xrEndFrame(session, &end));
    }
    void run() {
        init();
        while (!quit && !env->GetBooleanField(activity, closing)) {
            events();
            if (active && !quit)
                frame();
            else
                std::this_thread::sleep_for(std::chrono::milliseconds(15));
        }
    }
};

extern "C" JNIEXPORT void JNICALL Java_com_matiassantoro_lumosar_MainActivity_runXR(JNIEnv* env, jobject activity) {
    std::string error;
    try {
        LumosAR app(env, activity);
        app.run();
    } catch (const std::exception& e) {
        error = e.what();
    }
    auto ended = env->GetMethodID(env->GetObjectClass(activity), "ended", "(Ljava/lang/String;)V");
    env->CallVoidMethod(activity, ended, env->NewStringUTF(error.c_str()));
}
