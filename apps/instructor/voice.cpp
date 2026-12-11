// IDS instructor station - microphone capture for debrief voice notes (see voice.h).
#include "voice.h"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <mutex>

// Same configuration raylib compiles miniaudio with (raudio.c); the implementation lives in raylib.
#define MA_NO_JACK
#define MA_NO_WAV
#define MA_NO_FLAC
#define MA_NO_MP3
#define MA_NO_RESOURCE_MANAGER
#define MA_NO_NODE_GRAPH
#define MA_NO_ENGINE
#define MA_NO_GENERATION
#include "external/miniaudio.h"

struct VoiceRecorder::Impl {
    ma_context ctx{};
    ma_device dev{};
    bool haveCtx = false, haveDev = false;
    std::atomic<bool> rec{false};
    std::atomic<float> peak{0};
    std::mutex m;
    std::vector<std::int16_t> pcm;

    static void onData(ma_device* dv, void*, const void* input, ma_uint32 frames) {
        auto* self = static_cast<Impl*>(dv->pUserData);
        if (!self->rec || !input) return;
        const auto* s = static_cast<const std::int16_t*>(input);
        int pk = 0;
        for (ma_uint32 i = 0; i < frames; ++i) pk = std::max(pk, std::abs(static_cast<int>(s[i])));
        self->peak = std::max(self->peak.load() * 0.85f, pk / 32768.f);
        std::lock_guard<std::mutex> g(self->m);
        std::size_t room = static_cast<std::size_t>(kMaxSeconds * kRate) - std::min(self->pcm.size(), static_cast<std::size_t>(kMaxSeconds * kRate));
        self->pcm.insert(self->pcm.end(), s, s + std::min<std::size_t>(frames, room));
    }
};

VoiceRecorder::VoiceRecorder() : d_(new Impl) {}

VoiceRecorder::~VoiceRecorder() {
    if (d_->haveDev) ma_device_uninit(&d_->dev);
    if (d_->haveCtx) ma_context_uninit(&d_->ctx);
}

bool VoiceRecorder::start(std::string* error) {
    if (d_->rec) return true;
    if (!d_->haveCtx) {
        // IDS_VOICE_NULL=1 uses miniaudio's silent null device (tests and screenshots on PCs with no microphone)
        const char* nul = std::getenv("IDS_VOICE_NULL");
        ma_backend nullBackend[] = {ma_backend_null};
        ma_result r = nul && *nul == '1' ? ma_context_init(nullBackend, 1, nullptr, &d_->ctx) : ma_context_init(nullptr, 0, nullptr, &d_->ctx);
        if (r != MA_SUCCESS) { if (error) *error = "no audio system available"; return false; }
        if (!(nul && *nul == '1') && d_->ctx.backend == ma_backend_null) {   // only the silent fallback: no real audio
            ma_context_uninit(&d_->ctx);
            if (error) *error = "no microphone found";
            return false;
        }
        d_->haveCtx = true;
    }
    if (!d_->haveDev) {
        ma_device_config cfg = ma_device_config_init(ma_device_type_capture);
        cfg.capture.format = ma_format_s16;
        cfg.capture.channels = 1;
        cfg.sampleRate = kRate;
        cfg.dataCallback = &Impl::onData;
        cfg.pUserData = d_.get();
        if (ma_device_init(&d_->ctx, &cfg, &d_->dev) != MA_SUCCESS) { if (error) *error = "no microphone found"; return false; }
        d_->haveDev = true;
    }
    { std::lock_guard<std::mutex> g(d_->m); d_->pcm.clear(); }
    d_->peak = 0;
    d_->rec = true;
    if (ma_device_start(&d_->dev) != MA_SUCCESS) { d_->rec = false; if (error) *error = "the microphone could not be started"; return false; }
    return true;
}

void VoiceRecorder::stop() {
    if (!d_->rec) return;
    d_->rec = false;
    if (d_->haveDev) ma_device_stop(&d_->dev);
}

bool VoiceRecorder::recording() const { return d_->rec; }

double VoiceRecorder::seconds() const {
    std::lock_guard<std::mutex> g(d_->m);
    return static_cast<double>(d_->pcm.size()) / kRate;
}

float VoiceRecorder::level() const { return d_->peak; }

std::vector<std::int16_t> VoiceRecorder::take() {
    std::lock_guard<std::mutex> g(d_->m);
    std::vector<std::int16_t> out;
    out.swap(d_->pcm);
    return out;
}
