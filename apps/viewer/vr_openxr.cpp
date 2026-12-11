// IDS viewer - optional OpenXR headset output (see vr_openxr.h). Original code written against the
// Khronos OpenXR 1.0 API; no runtime- or vendor-specific code.
#include "vr_openxr.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#if defined(IDS_HAVE_OPENXR)
#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <unknwn.h>   // IUnknown, used by openxr_platform.h (left out by WIN32_LEAN_AND_MEAN)
#define XR_USE_PLATFORM_WIN32
#else
#include <X11/Xlib.h>
#include <time.h>
#include <GL/glx.h>
#define XR_USE_PLATFORM_XLIB
#endif
#define XR_USE_GRAPHICS_API_OPENGL
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#endif

namespace ids_vr {

#if defined(IDS_HAVE_OPENXR)

static constexpr int64_t kGL_SRGB8_ALPHA8 = 0x8C43, kGL_RGBA8 = 0x8058;

struct Session::Impl {
    XrInstance instance = XR_NULL_HANDLE;
    XrSystemId system = XR_NULL_SYSTEM_ID;
    XrSession session = XR_NULL_HANDLE;
    XrSpace baseSpace = XR_NULL_HANDLE;   // LOCAL as the runtime defines it
    XrSpace seatSpace = XR_NULL_HANDLE;   // LOCAL moved to the recentred seat pose
    XrSpace viewSpace = XR_NULL_HANDLE;
    XrSessionState state = XR_SESSION_STATE_UNKNOWN;
    bool running = false, quit = false, centred = false, recentreAsked = false, srgb = false;
    int w = 0, h = 0;
    XrSwapchain swap[2] = {XR_NULL_HANDLE, XR_NULL_HANDLE};
    std::vector<XrSwapchainImageOpenGLKHR> images[2];
    XrFrameState frame{XR_TYPE_FRAME_STATE};
    XrView views[2] = {{XR_TYPE_VIEW}, {XR_TYPE_VIEW}};
    std::string desc;

    bool check(XrResult r, const char* what, std::string* err) {
        if (XR_SUCCEEDED(r)) return true;
        char buf[XR_MAX_RESULT_STRING_SIZE] = "";
        if (instance) xrResultToString(instance, r, buf);
        if (err) *err = std::string(what) + " failed: " + (buf[0] ? buf : std::to_string(static_cast<int>(r)));
        else std::fprintf(stderr, "VR: %s failed (%s)\n", what, buf[0] ? buf : std::to_string(static_cast<int>(r)).c_str());
        return false;
    }

    void doRecenter(XrTime t) {
        XrSpaceLocation loc{XR_TYPE_SPACE_LOCATION};
        if (XR_FAILED(xrLocateSpace(viewSpace, baseSpace, t, &loc))) return;
        const XrSpaceLocationFlags need = XR_SPACE_LOCATION_ORIENTATION_VALID_BIT | XR_SPACE_LOCATION_POSITION_VALID_BIT;
        if ((loc.locationFlags & need) != need) return;
        // keep only the heading: the seat stays level even if the head is tilted when re-centring
        const XrQuaternionf& q = loc.pose.orientation;
        float fx = -2.f * (q.x * q.z + q.w * q.y), fz = -(1.f - 2.f * (q.x * q.x + q.y * q.y));   // view -Z in base space
        float yaw = std::atan2(-fx, -fz);
        XrReferenceSpaceCreateInfo ci{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
        ci.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
        ci.poseInReferenceSpace.orientation = {0, std::sin(yaw / 2), 0, std::cos(yaw / 2)};
        ci.poseInReferenceSpace.position = loc.pose.position;
        XrSpace ns = XR_NULL_HANDLE;
        if (XR_FAILED(xrCreateReferenceSpace(session, &ci, &ns))) return;
        if (seatSpace) xrDestroySpace(seatSpace);
        seatSpace = ns;
        centred = true;
    }
};

Session::Session() : p_(new Impl) {}
Session::~Session() { shutdown(); }
bool Session::compiledIn() { return true; }

bool Session::init(int supersamplePercent, std::string* err) {
    Impl& m = *p_;
    const char* exts[] = {XR_KHR_OPENGL_ENABLE_EXTENSION_NAME};
    XrInstanceCreateInfo ici{XR_TYPE_INSTANCE_CREATE_INFO};
    std::strncpy(ici.applicationInfo.applicationName, "IDS Simulator", XR_MAX_APPLICATION_NAME_SIZE - 1);
    ici.applicationInfo.applicationVersion = 1;
    std::strncpy(ici.applicationInfo.engineName, "IDS Engine", XR_MAX_ENGINE_NAME_SIZE - 1);
    ici.applicationInfo.engineVersion = 1;
    ici.applicationInfo.apiVersion = XR_MAKE_VERSION(1, 0, 0);
    ici.enabledExtensionCount = 1;
    ici.enabledExtensionNames = exts;
    XrResult r = xrCreateInstance(&ici, &m.instance);
    if (XR_FAILED(r)) {
        if (err) *err = r == XR_ERROR_RUNTIME_UNAVAILABLE || r == XR_ERROR_RUNTIME_FAILURE
                           ? "no OpenXR runtime is installed or active (start SteamVR, Oculus/Meta Link or Mixed Reality first and set it as the OpenXR runtime)"
                           : (r == XR_ERROR_EXTENSION_NOT_PRESENT ? "the active OpenXR runtime has no OpenGL support (XR_KHR_opengl_enable)"
                                                                  : "xrCreateInstance failed (" + std::to_string(static_cast<int>(r)) + ")");
        m.instance = XR_NULL_HANDLE;
        return false;
    }
    XrInstanceProperties ip{XR_TYPE_INSTANCE_PROPERTIES};
    xrGetInstanceProperties(m.instance, &ip);
    XrSystemGetInfo sgi{XR_TYPE_SYSTEM_GET_INFO};
    sgi.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    r = xrGetSystem(m.instance, &sgi, &m.system);
    if (XR_FAILED(r)) {
        if (err) *err = std::string("the OpenXR runtime (") + ip.runtimeName + ") sees no headset: connect and switch on the headset, then try again";
        shutdown();
        return false;
    }
    XrSystemProperties sp{XR_TYPE_SYSTEM_PROPERTIES};
    xrGetSystemProperties(m.instance, m.system, &sp);
    m.desc = std::string(ip.runtimeName) + " " + std::to_string(XR_VERSION_MAJOR(ip.runtimeVersion)) + "." +
             std::to_string(XR_VERSION_MINOR(ip.runtimeVersion)) + ", headset: " + sp.systemName;

    PFN_xrGetOpenGLGraphicsRequirementsKHR getReq = nullptr;
    xrGetInstanceProcAddr(m.instance, "xrGetOpenGLGraphicsRequirementsKHR", reinterpret_cast<PFN_xrVoidFunction*>(&getReq));
    XrGraphicsRequirementsOpenGLKHR req{XR_TYPE_GRAPHICS_REQUIREMENTS_OPENGL_KHR};
    if (!getReq || !m.check(getReq(m.instance, m.system, &req), "xrGetOpenGLGraphicsRequirementsKHR", err)) { shutdown(); return false; }
    if (XR_MAKE_VERSION(3, 3, 0) < req.minApiVersionSupported) {
        if (err) *err = "the OpenXR runtime needs a newer OpenGL than the 3.3 this program uses";
        shutdown(); return false;
    }

#if defined(_WIN32)
    XrGraphicsBindingOpenGLWin32KHR bind{XR_TYPE_GRAPHICS_BINDING_OPENGL_WIN32_KHR};
    bind.hDC = wglGetCurrentDC();
    bind.hGLRC = wglGetCurrentContext();
    if (!bind.hDC || !bind.hGLRC) { if (err) *err = "no current OpenGL context"; shutdown(); return false; }
#else
    XrGraphicsBindingOpenGLXlibKHR bind{XR_TYPE_GRAPHICS_BINDING_OPENGL_XLIB_KHR};
    bind.xDisplay = glXGetCurrentDisplay();
    bind.glxDrawable = glXGetCurrentDrawable();
    bind.glxContext = glXGetCurrentContext();
    if (!bind.xDisplay || !bind.glxContext) { if (err) *err = "no current GLX context (VR on Linux needs X11, not Wayland)"; shutdown(); return false; }
    int fbId = 0, n = 0;
    glXQueryContext(bind.xDisplay, bind.glxContext, GLX_FBCONFIG_ID, &fbId);
    int attrs[] = {GLX_FBCONFIG_ID, fbId, None};
    GLXFBConfig* cfgs = glXChooseFBConfig(bind.xDisplay, DefaultScreen(bind.xDisplay), attrs, &n);
    if (cfgs && n > 0) {
        bind.glxFBConfig = cfgs[0];
        if (XVisualInfo* vi = glXGetVisualFromFBConfig(bind.xDisplay, cfgs[0])) { bind.visualid = static_cast<uint32_t>(vi->visualid); XFree(vi); }
    }
    if (cfgs) XFree(cfgs);
#endif
    XrSessionCreateInfo sci{XR_TYPE_SESSION_CREATE_INFO};
    sci.next = &bind;
    sci.systemId = m.system;
    if (!m.check(xrCreateSession(m.instance, &sci, &m.session), "xrCreateSession", err)) { shutdown(); return false; }

    XrReferenceSpaceCreateInfo rci{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
    rci.poseInReferenceSpace.orientation.w = 1;
    rci.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
    if (!m.check(xrCreateReferenceSpace(m.session, &rci, &m.baseSpace), "LOCAL space", err)) { shutdown(); return false; }
    if (!m.check(xrCreateReferenceSpace(m.session, &rci, &m.seatSpace), "seat space", err)) { shutdown(); return false; }
    rci.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;
    if (!m.check(xrCreateReferenceSpace(m.session, &rci, &m.viewSpace), "VIEW space", err)) { shutdown(); return false; }

    uint32_t nv = 0;
    xrEnumerateViewConfigurationViews(m.instance, m.system, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 0, &nv, nullptr);
    if (nv != 2) { if (err) *err = "the headset does not offer a two-eye (stereo) view"; shutdown(); return false; }
    XrViewConfigurationView vcv[2] = {{XR_TYPE_VIEW_CONFIGURATION_VIEW}, {XR_TYPE_VIEW_CONFIGURATION_VIEW}};
    xrEnumerateViewConfigurationViews(m.instance, m.system, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 2, &nv, vcv);
    double ss = (supersamplePercent < 50 ? 50 : (supersamplePercent > 200 ? 200 : supersamplePercent)) / 100.0;
    m.w = static_cast<int>(vcv[0].recommendedImageRectWidth * ss);
    m.h = static_cast<int>(vcv[0].recommendedImageRectHeight * ss);
    if (m.w > static_cast<int>(vcv[0].maxImageRectWidth)) m.w = static_cast<int>(vcv[0].maxImageRectWidth);
    if (m.h > static_cast<int>(vcv[0].maxImageRectHeight)) m.h = static_cast<int>(vcv[0].maxImageRectHeight);

    uint32_t nf = 0;
    xrEnumerateSwapchainFormats(m.session, 0, &nf, nullptr);
    std::vector<int64_t> formats(nf);
    xrEnumerateSwapchainFormats(m.session, nf, &nf, formats.data());
    int64_t fmt = 0;
    for (int64_t f : formats) if (f == kGL_SRGB8_ALPHA8) fmt = f;
    if (!fmt) for (int64_t f : formats) if (f == kGL_RGBA8) fmt = f;
    if (!fmt) { if (err) *err = "the OpenXR runtime offers no 8-bit RGBA swapchain"; shutdown(); return false; }
    m.srgb = fmt == kGL_SRGB8_ALPHA8;
    for (int e = 0; e < 2; ++e) {
        XrSwapchainCreateInfo ci{XR_TYPE_SWAPCHAIN_CREATE_INFO};
        ci.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT;
        ci.format = fmt;
        ci.sampleCount = 1;
        ci.width = static_cast<uint32_t>(m.w);
        ci.height = static_cast<uint32_t>(m.h);
        ci.faceCount = 1; ci.arraySize = 1; ci.mipCount = 1;
        if (!m.check(xrCreateSwapchain(m.session, &ci, &m.swap[e]), "xrCreateSwapchain", err)) { shutdown(); return false; }
        uint32_t ni = 0;
        xrEnumerateSwapchainImages(m.swap[e], 0, &ni, nullptr);
        m.images[e].assign(ni, XrSwapchainImageOpenGLKHR{XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_KHR});
        xrEnumerateSwapchainImages(m.swap[e], ni, &ni, reinterpret_cast<XrSwapchainImageBaseHeader*>(m.images[e].data()));
    }
    m.desc += ", " + std::to_string(m.w) + " x " + std::to_string(m.h) + " per eye";
    return true;
}

void Session::shutdown() {
    Impl& m = *p_;
    for (auto& s : m.swap) if (s) { xrDestroySwapchain(s); s = XR_NULL_HANDLE; }
    if (m.viewSpace) { xrDestroySpace(m.viewSpace); m.viewSpace = XR_NULL_HANDLE; }
    if (m.seatSpace) { xrDestroySpace(m.seatSpace); m.seatSpace = XR_NULL_HANDLE; }
    if (m.baseSpace) { xrDestroySpace(m.baseSpace); m.baseSpace = XR_NULL_HANDLE; }
    if (m.session) {
        if (m.running) {   // ask the runtime to stop the session and wait (briefly) until it says so
            xrRequestExitSession(m.session);
            for (int i = 0; i < 100 && m.running && m.state != XR_SESSION_STATE_STOPPING; ++i) {
                XrEventDataBuffer ev{XR_TYPE_EVENT_DATA_BUFFER};
                while (xrPollEvent(m.instance, &ev) == XR_SUCCESS) {
                    if (ev.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) m.state = reinterpret_cast<XrEventDataSessionStateChanged*>(&ev)->state;
                    ev = XrEventDataBuffer{XR_TYPE_EVENT_DATA_BUFFER};
                }
                if (m.state == XR_SESSION_STATE_STOPPING) break;
#if defined(_WIN32)
                Sleep(10);
#else
                struct timespec ts{0, 10000000}; nanosleep(&ts, nullptr);
#endif
            }
            if (m.state == XR_SESSION_STATE_STOPPING) xrEndSession(m.session);
        }
        xrDestroySession(m.session); m.session = XR_NULL_HANDLE;
    }
    if (m.instance) { xrDestroyInstance(m.instance); m.instance = XR_NULL_HANDLE; }
    m.running = false;
}

bool Session::poll() {
    Impl& m = *p_;
    if (!m.instance) return !m.quit;
    XrEventDataBuffer ev{XR_TYPE_EVENT_DATA_BUFFER};
    while (xrPollEvent(m.instance, &ev) == XR_SUCCESS) {
        if (ev.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) {
            const auto& sc = *reinterpret_cast<XrEventDataSessionStateChanged*>(&ev);
            m.state = sc.state;
            if (sc.state == XR_SESSION_STATE_READY) {
                XrSessionBeginInfo bi{XR_TYPE_SESSION_BEGIN_INFO};
                bi.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
                if (XR_SUCCEEDED(xrBeginSession(m.session, &bi))) { m.running = true; std::printf("VR: headset session started\n"); }
            } else if (sc.state == XR_SESSION_STATE_STOPPING) {
                xrEndSession(m.session); m.running = false;
                std::printf("VR: headset session paused\n");
            } else if (sc.state == XR_SESSION_STATE_EXITING || sc.state == XR_SESSION_STATE_LOSS_PENDING) {
                m.quit = true;
            }
        } else if (ev.type == XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING) {
            m.quit = true;
        } else if (ev.type == XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING) {
            m.recentreAsked = true;   // the user re-centred in the runtime's own menu
        }
        ev = XrEventDataBuffer{XR_TYPE_EVENT_DATA_BUFFER};
    }
    return !m.quit;
}

bool Session::running() const { return p_->running; }

bool Session::beginFrame(Frame& f) {
    Impl& m = *p_;
    f = Frame{};
    if (!m.running) return false;
    m.frame = XrFrameState{XR_TYPE_FRAME_STATE};
    XrFrameWaitInfo wi{XR_TYPE_FRAME_WAIT_INFO};
    if (!m.check(xrWaitFrame(m.session, &wi, &m.frame), "xrWaitFrame", nullptr)) return false;
    XrFrameBeginInfo bi{XR_TYPE_FRAME_BEGIN_INFO};
    if (XR_FAILED(xrBeginFrame(m.session, &bi))) return false;
    f.shouldRender = m.frame.shouldRender == XR_TRUE;
    if (!f.shouldRender) return true;
    if (!m.centred || m.recentreAsked) { m.recentreAsked = false; m.doRecenter(m.frame.predictedDisplayTime); }
    XrViewLocateInfo li{XR_TYPE_VIEW_LOCATE_INFO};
    li.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
    li.displayTime = m.frame.predictedDisplayTime;
    li.space = m.seatSpace;
    XrViewState vs{XR_TYPE_VIEW_STATE};
    uint32_t n = 0;
    m.views[0] = XrView{XR_TYPE_VIEW}; m.views[1] = XrView{XR_TYPE_VIEW};
    if (XR_FAILED(xrLocateViews(m.session, &li, &vs, 2, &n, m.views)) || n != 2) { f.shouldRender = false; return true; }
    f.tracked = (vs.viewStateFlags & XR_VIEW_STATE_ORIENTATION_VALID_BIT) != 0;
    if (!f.tracked) { f.shouldRender = false; return true; }
    for (int e = 0; e < 2; ++e) {
        const XrView& v = m.views[e];
        f.eyes[e].pos[0] = v.pose.position.x; f.eyes[e].pos[1] = v.pose.position.y; f.eyes[e].pos[2] = v.pose.position.z;
        f.eyes[e].quat[0] = v.pose.orientation.x; f.eyes[e].quat[1] = v.pose.orientation.y;
        f.eyes[e].quat[2] = v.pose.orientation.z; f.eyes[e].quat[3] = v.pose.orientation.w;
        f.eyes[e].angleLeft = v.fov.angleLeft; f.eyes[e].angleRight = v.fov.angleRight;
        f.eyes[e].angleUp = v.fov.angleUp; f.eyes[e].angleDown = v.fov.angleDown;
    }
    return true;
}

unsigned int Session::acquire(int eye) {
    Impl& m = *p_;
    uint32_t idx = 0;
    XrSwapchainImageAcquireInfo ai{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
    if (XR_FAILED(xrAcquireSwapchainImage(m.swap[eye], &ai, &idx))) return 0;
    XrSwapchainImageWaitInfo wi{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
    wi.timeout = XR_INFINITE_DURATION;
    if (XR_FAILED(xrWaitSwapchainImage(m.swap[eye], &wi))) return 0;
    return m.images[eye][idx].image;
}

void Session::release(int eye) {
    XrSwapchainImageReleaseInfo ri{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
    xrReleaseSwapchainImage(p_->swap[eye], &ri);
}

void Session::endFrame(bool rendered) {
    Impl& m = *p_;
    XrCompositionLayerProjectionView pv[2] = {{XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW}, {XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW}};
    for (int e = 0; e < 2; ++e) {
        pv[e].pose = m.views[e].pose;
        pv[e].fov = m.views[e].fov;
        pv[e].subImage.swapchain = m.swap[e];
        pv[e].subImage.imageRect.offset = {0, 0};
        pv[e].subImage.imageRect.extent = {m.w, m.h};
        pv[e].subImage.imageArrayIndex = 0;
    }
    XrCompositionLayerProjection layer{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
    layer.space = m.seatSpace;
    layer.viewCount = 2;
    layer.views = pv;
    const XrCompositionLayerBaseHeader* layers[] = {reinterpret_cast<XrCompositionLayerBaseHeader*>(&layer)};
    XrFrameEndInfo ei{XR_TYPE_FRAME_END_INFO};
    ei.displayTime = m.frame.predictedDisplayTime;
    ei.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    ei.layerCount = rendered && m.frame.shouldRender ? 1 : 0;
    ei.layers = layers;
    m.check(xrEndFrame(m.session, &ei), "xrEndFrame", nullptr);
}

void Session::recenter() { p_->recentreAsked = true; }
int Session::width() const { return p_->w; }
int Session::height() const { return p_->h; }
bool Session::srgbSwapchain() const { return p_->srgb; }
std::string Session::description() const { return p_->desc; }

#else   // built without OpenXR

struct Session::Impl {};
Session::Session() : p_(new Impl) {}
Session::~Session() = default;
bool Session::compiledIn() { return false; }
bool Session::init(int, std::string* err) {
    if (err) *err = "this build has no VR support (rebuild with -DIDS_WITH_OPENXR=ON)";
    return false;
}
void Session::shutdown() {}
bool Session::poll() { return true; }
bool Session::running() const { return false; }
bool Session::beginFrame(Frame& f) { f = Frame{}; return false; }
unsigned int Session::acquire(int) { return 0; }
void Session::release(int) {}
void Session::endFrame(bool) {}
void Session::recenter() {}
int Session::width() const { return 0; }
int Session::height() const { return 0; }
bool Session::srgbSwapchain() const { return false; }
std::string Session::description() const { return "not built"; }

#endif

}  // namespace ids_vr
