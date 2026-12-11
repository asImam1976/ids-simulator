// IDS instructor station - client side of the driver-station UDP protocol (docs/INTERFACES.md).
// One StationLink per driver station: a request queue with one request in flight (so replies
// match requests), periodic status/log polling, telemetry subscription and recording download.
#pragma once
#include <deque>
#include <functional>
#include <string>
#include <vector>
#include "ids/json.h"
#include "ids/net.h"
#include "ids/session.h"

struct TelSample { float t, speedKph, score, rpm, throttle, brake; };

class StationLink {
public:
    using Callback = std::function<void(bool ok, const ids::Json& reply)>;

    StationLink(std::string host, int port, int telemetryPort);
    std::string label() const { return host_ + ":" + std::to_string(port_); }
    const std::string& host() const { return host_; }

    void request(const std::string& text, Callback cb = nullptr);   // queued, answered in order
    void update(double now);                                         // call every frame

    // Download the station's current recording in chunks; cb receives the parsed recording.
    void fetchRecording(std::function<void(bool ok, const ids::Json& recording, const std::string& error)> cb);
    double fetchProgress() const { return fetchTotal_ > 0 ? double(fetchBuf_.size()) / fetchTotal_ : 0.0; }
    bool fetching() const { return fetching_; }

    // state
    bool online() const { return online_; }
    bool telemetryLive(double now) const { return haveTel_ && now - lastTelWall_ < 0.25; }
    const ids::Json& info() const { return info_; }
    const ids::Json& lessons() const { return lessons_; }
    const ids::TelemetryPacketV1& telemetry() const { return tel_; }
    bool haveTelemetry() const { return haveTel_; }
    std::uint32_t lostPackets() const { return lost_; }
    int telemetryPort() const { return telPortBound_; }
    const std::vector<std::string>& log() const { return log_; }
    const std::deque<TelSample>& history() const { return hist_; }
    const std::vector<std::pair<float, float>>& trail() const { return trail_; }
    double generation() const { return info_.get("generation", -1.0); }
    std::uint64_t changeCounter() const { return changes_; }   // bumps when the lesson/generation changes
    void refreshLessons();
    // AI traffic, pedestrians and the other trainee vehicles of a shared session (the "traffic"
    // command), polled while the station runs traffic or several driver slots; null otherwise.
    const ids::Json& traffic() const { return traffic_; }

private:
    struct Req { std::string text; Callback cb; };
    void onInfo(const ids::Json& j);
    void fetchNext();
    std::string host_; int port_;
    ids::UdpSocket cmd_, telSock_;
    int telPortBound_ = 0;
    std::deque<Req> queue_;
    bool inflight_ = false; double sentAt_ = 0; Req cur_;
    bool online_ = false; int timeouts_ = 0;
    double nextInfo_ = 0, nextLog_ = 0, nextSub_ = 0, lastTelWall_ = -1e9;
    bool infoPending_ = false, logPending_ = false, trafficPending_ = false;
    double nextTraffic_ = 0;
    ids::Json traffic_;
    ids::Json info_, lessons_;
    ids::TelemetryPacketV1 tel_{};
    bool haveTel_ = false; std::uint32_t lastSeq_ = 0, lost_ = 0;
    std::vector<std::string> log_; std::size_t logNext_ = 0; double logGen_ = -1;
    std::deque<TelSample> hist_;
    std::vector<std::pair<float, float>> trail_;
    double lastGen_ = -2; std::uint64_t changes_ = 0;
    // recording download
    bool fetching_ = false; std::string fetchBuf_; long long fetchTotal_ = 0; int fetchRetries_ = 0;
    std::function<void(bool, const ids::Json&, const std::string&)> fetchCb_;
};
