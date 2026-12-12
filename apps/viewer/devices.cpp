#include "devices.h"
#include <cmath>
#include <cstdio>

#ifdef IDS_HAVE_SDL
#define SDL_MAIN_HANDLED
#include <SDL.h>
#include <map>

namespace ids {

struct DeviceManager::Impl {
    struct Dev {
        SDL_Joystick* js = nullptr;
        SDL_Haptic* haptic = nullptr;
        int effect = -1;
        std::string guid, name;
        SDL_JoystickID id = -1;
    };
    std::map<SDL_JoystickID, Dev> devs;

    void open(int index) {
        // The devices present at start-up also arrive as "added" events: open each one once.
        SDL_JoystickID inst = SDL_JoystickGetDeviceInstanceID(index);
        if (devs.count(inst)) return;
        SDL_Joystick* js = SDL_JoystickOpen(index);
        if (!js) return;
        Dev d; d.js = js; d.id = SDL_JoystickInstanceID(js);
        char g[64]; SDL_JoystickGetGUIDString(SDL_JoystickGetGUID(js), g, sizeof g);
        d.guid = g;
        const char* serial = SDL_JoystickGetSerial(js);
        if (serial && *serial) d.guid += std::string("-") + serial;  // distinguish identical models
        d.name = SDL_JoystickName(js) ? SDL_JoystickName(js) : "joystick";
        if (SDL_JoystickIsHaptic(js)) {
            d.haptic = SDL_HapticOpenFromJoystick(js);
            if (d.haptic && (SDL_HapticQuery(d.haptic) & SDL_HAPTIC_CONSTANT)) {
                SDL_HapticEffect e{};
                e.type = SDL_HAPTIC_CONSTANT;
                e.constant.direction.type = SDL_HAPTIC_CARTESIAN;
                e.constant.direction.dir[0] = 1;
                e.constant.length = SDL_HAPTIC_INFINITY;
                e.constant.level = 0;
                d.effect = SDL_HapticNewEffect(d.haptic, &e);
                if (d.effect >= 0) SDL_HapticRunEffect(d.haptic, d.effect, 1);
                if (SDL_HapticQuery(d.haptic) & SDL_HAPTIC_AUTOCENTER) SDL_HapticSetAutocenter(d.haptic, 0);
            }
        }
        std::printf("[devices] connected: %s  guid=%s  axes=%d buttons=%d ffb=%s\n", d.name.c_str(), d.guid.c_str(),
                    SDL_JoystickNumAxes(js), SDL_JoystickNumButtons(js), d.effect >= 0 ? "constant" : "no");
        devs[d.id] = d;
    }
    void close(SDL_JoystickID id) {
        auto it = devs.find(id);
        if (it == devs.end()) return;
        std::printf("[devices] disconnected: %s\n", it->second.name.c_str());
        if (it->second.haptic) SDL_HapticClose(it->second.haptic);
        SDL_JoystickClose(it->second.js);
        devs.erase(it);
    }
};

bool DeviceManager::init() {
    SDL_SetMainReady();
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    if (SDL_Init(SDL_INIT_JOYSTICK | SDL_INIT_HAPTIC | SDL_INIT_EVENTS) != 0) {
        std::printf("[devices] SDL init failed: %s\n", SDL_GetError());
        return false;
    }
    impl_ = new Impl;
    for (int i = 0; i < SDL_NumJoysticks(); ++i) impl_->open(i);
    ok_ = true;
    return true;
}

void DeviceManager::shutdown() {
    if (!impl_) return;
    std::vector<SDL_JoystickID> ids;
    for (auto& [id, d] : impl_->devs) ids.push_back(id);
    for (auto id : ids) impl_->close(id);
    delete impl_; impl_ = nullptr;
    SDL_Quit();
}

void DeviceManager::poll() {
    if (!impl_) return;
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        if (e.type == SDL_JOYDEVICEADDED) impl_->open(e.jdevice.which);
        else if (e.type == SDL_JOYDEVICEREMOVED) impl_->close(e.jdevice.which);
    }
    SDL_JoystickUpdate();
    states_.clear();
    for (auto& [id, d] : impl_->devs) {
        RawDeviceState s; s.guid = d.guid; s.name = d.name; s.connected = SDL_JoystickGetAttached(d.js);
        for (int a = 0; a < SDL_JoystickNumAxes(d.js); ++a) s.axes.push_back(SDL_JoystickGetAxis(d.js, a));
        for (int b = 0; b < SDL_JoystickNumButtons(d.js); ++b) s.buttons.push_back(SDL_JoystickGetButton(d.js, b) != 0);
        // Hats -> 4 virtual buttons each, appended after physical buttons.
        for (int h = 0; h < SDL_JoystickNumHats(d.js); ++h) {
            Uint8 v = SDL_JoystickGetHat(d.js, h);
            s.buttons.push_back(v & SDL_HAT_UP); s.buttons.push_back(v & SDL_HAT_RIGHT);
            s.buttons.push_back(v & SDL_HAT_DOWN); s.buttons.push_back(v & SDL_HAT_LEFT);
        }
        states_.push_back(s);
    }
}

void DeviceManager::setForceFeedback(const CalibrationProfile& cal, double torqueNm, bool enabled) {
    if (!impl_) return;
    for (auto& [id, d] : impl_->devs) {
        if (d.effect < 0) continue;
        bool target = cal.steering.deviceGuid.empty() || cal.steering.deviceGuid == "*" || cal.steering.deviceGuid == d.guid;
        if (!target) continue;
        double lvl = enabled ? -torqueNm / std::max(0.1, cal.ffbMaxTorqueNm) * cal.ffbGain : 0.0;
        if (cal.ffbInvert) lvl = -lvl;
        lvl = std::max(-1.0, std::min(1.0, lvl));
        SDL_HapticEffect e{};
        e.type = SDL_HAPTIC_CONSTANT;
        e.constant.direction.type = SDL_HAPTIC_CARTESIAN;
        e.constant.direction.dir[0] = 1;
        e.constant.length = SDL_HAPTIC_INFINITY;
        e.constant.level = static_cast<Sint16>(lvl * 32767);
        SDL_HapticUpdateEffect(d.haptic, d.effect, &e);
    }
}

std::string DeviceManager::describe() const {
    std::string out;
    if (!impl_) return "no device backend\n";
    for (auto& [id, d] : impl_->devs) {
        char b[512];
        std::snprintf(b, sizeof b, "%s\n  guid: %s\n  axes: %d  buttons: %d  hats: %d  force feedback: %s\n", d.name.c_str(), d.guid.c_str(),
                      SDL_JoystickNumAxes(d.js), SDL_JoystickNumButtons(d.js), SDL_JoystickNumHats(d.js), d.effect >= 0 ? "constant force" : "none");
        out += b;
    }
    if (out.empty()) out = "no joysticks connected\n";
    return out;
}

}  // namespace ids

#else  // no SDL: keyboard only

namespace ids {
struct DeviceManager::Impl {};
bool DeviceManager::init() { return false; }
void DeviceManager::shutdown() {}
void DeviceManager::poll() {}
void DeviceManager::setForceFeedback(const CalibrationProfile&, double, bool) {}
std::string DeviceManager::describe() const { return "built without SDL2: keyboard input only\n"; }
}  // namespace ids

#endif
