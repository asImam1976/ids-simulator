#include "ids/replay_player.h"
#include <algorithm>
#include <cstdio>

namespace ids {

bool ReplayPlayer::load(const Json& rec, const std::string& dataDir, std::string* error) {
    rec_ = rec;
    s_ = std::make_unique<Session>();
    done_ = false; ii_ = ci_ = 0; cur_ = DriverInputs{}; samples_.clear();
    std::string lessonFile = rec["lesson_file"].str();
    std::string err;
    if (!s_->load(lessonFile, dataDir, &err)) {
        // Recordings made on another PC carry that PC's path: fall back to <data>/lessons/<id>.json.
        std::string alt = dataDir + "/lessons/" + rec["lesson"].str() + ".json";
        std::string err2;
        if (!s_->load(alt, dataDir, &err2)) { if (error) *error = err; return false; }
    }
    ticks_ = static_cast<long long>(rec["ticks"].num());
    slot_ = std::max(0, std::min(static_cast<int>(rec.get("slot", 0.0)), s_->slots() - 1));
    feed_.begin(s_->slots());
    recordedHash_ = rec["final_state_hash"].str();
    samples_.reserve(static_cast<std::size_t>(ticks_ + 2));
    sample();
    return true;
}

void ReplayPlayer::sample() {
    const Vehicle& v = *s_->world.vehicles[static_cast<std::size_t>(slot_)];
    cur_ = s_->lastInputsOf(slot_);
    const auto& t = v.telemetry();
    const auto& ps = v.powertrain().state();
    ReplaySample r{};
    r.t = static_cast<float>(s_->world.time());
    r.x = static_cast<float>(t.position.x); r.y = static_cast<float>(t.position.y); r.yaw = static_cast<float>(t.yaw);
    r.speedKph = static_cast<float>(t.speedKph); r.rpm = static_cast<float>(ps.engineRpm);
    r.gear = static_cast<std::int8_t>(ps.gear);
    r.steerDeg = static_cast<float>(t.steeringWheelDeg);
    r.throttle = static_cast<float>(cur_.throttle); r.brake = static_cast<float>(cur_.brake); r.clutch = static_cast<float>(cur_.clutch);
    r.score = static_cast<float>(s_->assessorOf(slot_).score());
    r.logSize = static_cast<std::uint32_t>(s_->log.size());
    samples_.push_back(r);
}

bool ReplayPlayer::step(int maxTicks) {
    if (done_ || !s_) return false;
    for (int n = 0; n < maxTicks; ++n) {
        if (s_->world.tickCount() >= ticks_ || s_->finished()) { done_ = true; break; }
        // Same order as Session::replay: commands for this tick, then the inputs in force, then tick.
        feed_.step(*s_, rec_);
        sample();
    }
    if (s_->world.tickCount() >= ticks_ || s_->finished()) done_ = true;
    return !done_;
}

double ReplayPlayer::progress() const {
    if (!s_ || ticks_ <= 0) return done_ ? 1.0 : 0.0;
    return done_ ? 1.0 : static_cast<double>(s_->world.tickCount()) / static_cast<double>(ticks_);
}

const ReplaySample* ReplayPlayer::sampleAt(double t) const {
    if (samples_.empty()) return nullptr;
    // samples are 10 ms apart starting at samples_[0].t
    double i = (t - samples_[0].t) / 0.01;
    if (i <= 0) return &samples_[0];
    std::size_t k = static_cast<std::size_t>(i + 1e-6);
    return &samples_[std::min(k, samples_.size() - 1)];
}

std::string ReplayPlayer::replayHash() const {
    char h[32]; std::snprintf(h, sizeof h, "%016llx", static_cast<unsigned long long>(s_ ? s_->stateHash() : 0));
    return h;
}

}  // namespace ids
