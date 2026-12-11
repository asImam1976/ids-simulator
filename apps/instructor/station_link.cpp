#include "station_link.h"
#include <cmath>
#include <cstring>

using ids::Json;

StationLink::StationLink(std::string host, int port, int telemetryPort) : host_(std::move(host)), port_(port) {
    cmd_.open();
    for (int p = telemetryPort; p < telemetryPort + 50; ++p)
        if (telSock_.bind(p)) { telPortBound_ = p; break; }
}

void StationLink::request(const std::string& text, Callback cb) { queue_.push_back({text, std::move(cb)}); }

void StationLink::refreshLessons() {
    request("lessons", [this](bool ok, const Json& r) { if (ok) lessons_ = r["lessons"]; });
}

void StationLink::onInfo(const Json& j) {
    info_ = j;
    double g = j.get("generation", -1.0);
    std::string lesson = j.get("lesson", "");
    if (g != lastGen_) { lastGen_ = g; ++changes_; trail_.clear(); hist_.clear(); }
}

void StationLink::update(double now) {
    // ---- replies
    char buf[65536];
    for (int n; (n = cmd_.receive(buf, sizeof buf - 1)) > 0;) {
        buf[n] = 0;
        if (!inflight_) continue;   // late reply to a timed-out request
        Json r;
        try { r = Json::parse(std::string(buf, n)); } catch (const std::exception&) { continue; }
        // Ignore stale replies that answer a different command.
        if (r.has("command") && r["command"].str() != cur_.text) continue;
        if (r.has("queued") && r["queued"].str() != cur_.text) continue;
        inflight_ = false; online_ = true; timeouts_ = 0;
        Req done = std::move(cur_);
        if (done.cb) done.cb(r.getBool("ok", true), r);
    }
    if (inflight_ && now - sentAt_ > 0.5) {
        inflight_ = false;
        if (++timeouts_ >= 2) online_ = false;
        Req done = std::move(cur_);
        if (done.cb) done.cb(false, Json());
    }
    // ---- periodic polls (only when idle, so user commands are never delayed behind them)
    if (now >= nextSub_ && telPortBound_ > 0) { nextSub_ = now + 3.0; request("subscribe " + std::to_string(telPortBound_)); }
    if (now >= nextInfo_ && !infoPending_) {
        nextInfo_ = now + 0.25; infoPending_ = true;
        request("info", [this](bool ok, const Json& r) {
            infoPending_ = false;
            if (ok) { bool first = info_.isNull(); onInfo(r); if (first || lessons_.isNull()) refreshLessons(); }
        });
    }
    if (now >= nextLog_ && !logPending_ && online_) {
        nextLog_ = now + 0.25; logPending_ = true;
        request("log " + std::to_string(logNext_), [this](bool ok, const Json& r) {
            logPending_ = false;
            if (!ok) return;
            double gen = r.get("generation", -1.0);
            std::size_t from = static_cast<std::size_t>(r.get("from", 0.0));
            if (gen != logGen_ || from != logNext_) { log_.clear(); logGen_ = gen; logNext_ = 0; if (from != 0) return; }
            for (auto& l : r["lines"].items()) log_.push_back(l.str());
            logNext_ = static_cast<std::size_t>(r.get("next", static_cast<double>(logNext_)));
            if (logNext_ < static_cast<std::size_t>(r.get("size", 0.0))) nextLog_ = 0;   // more waiting
        });
    }
    const bool wantsTraffic = info_.isObject() && (info_.has("traffic_vehicles") || info_.get("slots", 1.0) > 1 || info_.get("signals", 0.0) > 0);
    if (!wantsTraffic) traffic_ = Json();
    if (wantsTraffic && now >= nextTraffic_ && !trafficPending_ && online_) {
        nextTraffic_ = now + 0.2; trafficPending_ = true;
        request("traffic", [this](bool ok, const Json& r) { trafficPending_ = false; if (ok) traffic_ = r; });
    }
    // ---- send next request
    if (!inflight_ && !queue_.empty()) {
        cur_ = std::move(queue_.front()); queue_.pop_front();
        cmd_.sendTo(host_, port_, cur_.text.data(), cur_.text.size());
        inflight_ = true; sentAt_ = now;
    }
    // ---- telemetry
    for (int n; (n = telSock_.receive(buf, sizeof buf)) > 0;) {
        if (n != static_cast<int>(sizeof(ids::TelemetryPacketV1)) || std::memcmp(buf, "IDS1", 4) != 0) continue;
        ids::TelemetryPacketV1 p; std::memcpy(&p, buf, sizeof p);
        if (haveTel_ && p.sequence > lastSeq_ + 1 && p.sequence - lastSeq_ < 1000) lost_ += p.sequence - lastSeq_ - 1;
        if (haveTel_ && p.time + 0.5f < tel_.time) { hist_.clear(); trail_.clear(); }   // lesson restarted
        lastSeq_ = p.sequence; tel_ = p; haveTel_ = true; lastTelWall_ = now;
        if (!(p.status & 1u)) {
            if (hist_.empty() || p.time - hist_.back().t >= 0.05f)
                hist_.push_back({p.time, p.speed * 3.6f, p.score, p.engineRpm, p.throttle, p.brake});
            while (!hist_.empty() && hist_.back().t - hist_.front().t > 120.f) hist_.pop_front();
            if (trail_.empty() || std::hypot(p.position[0] - trail_.back().first, p.position[1] - trail_.back().second) > 0.5f)
                trail_.push_back({p.position[0], p.position[1]});
        }
    }
}

void StationLink::fetchRecording(std::function<void(bool, const Json&, const std::string&)> cb) {
    if (fetching_) return;
    fetching_ = true; fetchBuf_.clear(); fetchTotal_ = 0; fetchCb_ = std::move(cb);
    fetchNext();
}

void StationLink::fetchNext() {
    request("fetch_recording " + std::to_string(fetchBuf_.size()), [this](bool ok, const Json& r) {
        if (!ok) {   // one retry per chunk on timeout, then give up
            if (++fetchRetries_ <= 3) { fetchNext(); return; }
            fetchRetries_ = 0; fetching_ = false; fetchCb_(false, Json(), "station did not answer"); return;
        }
        fetchRetries_ = 0;
        if (static_cast<std::size_t>(r.get("offset", -1.0)) != fetchBuf_.size()) { fetchNext(); return; }
        fetchTotal_ = static_cast<long long>(r.get("total", 0.0));
        fetchBuf_ += r["data"].str();
        if (static_cast<long long>(fetchBuf_.size()) < fetchTotal_ && !r["data"].str().empty()) { fetchNext(); return; }
        fetching_ = false;
        try { fetchCb_(true, Json::parse(fetchBuf_), ""); }
        catch (const std::exception& e) { fetchCb_(false, Json(), e.what()); }
    });
}
