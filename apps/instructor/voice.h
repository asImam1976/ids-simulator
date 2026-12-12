// IDS instructor station - microphone capture for debrief voice notes.
//
// Uses the miniaudio library that raylib already builds in (raudio.c), so no extra dependency:
// 16 kHz mono 16-bit, at most kMaxSeconds per note. Kept in its own file because miniaudio pulls in
// platform headers that clash with raylib's names. With no microphone, start() fails with a reason.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

class VoiceRecorder {
public:
    static constexpr int kRate = 16000;
    static constexpr double kMaxSeconds = 120;
    VoiceRecorder();
    ~VoiceRecorder();
    bool start(std::string* error);
    void stop();
    bool recording() const;
    double seconds() const;
    float level() const;                         // recent peak 0..1, for a meter
    std::vector<std::int16_t> take();            // the recorded samples (clears them)

private:
    struct Impl;
    std::unique_ptr<Impl> d_;
};
