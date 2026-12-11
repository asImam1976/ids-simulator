// IDS Engine - step-by-step replay for after-action review.
//
// Re-simulates a recording tick by tick (exactly as Session::replay does) so a viewer can show
// the run progressively, scrub a timeline and confirm at the end that the re-simulated final
// state hash matches the one recorded at the station (spec section 4.5 assessment integrity).
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include "ids/session.h"

namespace ids {

struct ReplaySample {
    float t, x, y, yaw;
    float speedKph, rpm;
    std::int8_t gear;
    float steerDeg, throttle, brake, clutch;
    float score;
    std::uint32_t logSize;     // session log lines available at this sample
};

class ReplayPlayer {
public:
    bool load(const Json& recording, const std::string& dataDir, std::string* error = nullptr);
    // Advance up to maxTicks control ticks. Returns true while there is more to simulate.
    bool step(int maxTicks);
    bool done() const { return done_; }
    double progress() const;               // 0..1 of recorded ticks simulated
    double duration() const { return ticks_ * 0.01; }
    const Session& session() const { return *s_; }
    const std::vector<ReplaySample>& samples() const { return samples_; }
    const ReplaySample* sampleAt(double t) const;   // nearest earlier sample
    std::string recordedHash() const { return recordedHash_; }
    std::string replayHash() const;        // valid once done()
    bool hashMatches() const { return done_ && replayHash() == recordedHash_; }
    Json report() const { return s_->assessorOf(slot_).report(); }
    int slot() const { return slot_; }
    const Json& recording() const { return rec_; }

private:
    void sample();
    Json rec_;
    std::unique_ptr<Session> s_;
    long long ticks_ = 0;
    std::size_t ii_ = 0, ci_ = 0;
    DriverInputs cur_;
    Session::ReplayFeed feed_;           // shared sessions: every driver's inputs
    int slot_ = 0;                       // the driver this recording is about
    bool done_ = false;
    std::string recordedHash_;
    std::vector<ReplaySample> samples_;
};

}  // namespace ids
