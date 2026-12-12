// IDS Engine - after-action debrief: numbered faults, notes, voice notes and the PDF handout.
#include "ids/debrief.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <sstream>
#include "ids/analytics.h"
#include "pdf_doc.h"

namespace fs = std::filesystem;

namespace ids {

namespace {

std::string fmtd(const char* f, double v) { char b[64]; std::snprintf(b, sizeof b, f, v); return b; }

std::string clock(double t) {   // 754.2 -> "12:34"
    if (t < 0) t = 0;
    int s = static_cast<int>(t + 0.5);
    char b[32]; std::snprintf(b, sizeof b, "%d:%02d", s / 60, s % 60);
    return b;
}

bool validNoteId(const std::string& id) {
    if (id.empty() || id.size() > 64) return false;
    for (char c : id) if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-')) return false;
    return true;
}

bool writeBytes(const fs::path& p, const std::string& bytes, std::string* error) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    fs::path tmp = p; tmp += ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary);
        if (!f) { if (error) *error = "cannot write " + p.string(); return false; }
        f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        if (!f) { if (error) *error = "cannot write " + p.string(); return false; }
    }
    fs::rename(tmp, p, ec);
    if (ec) { fs::remove(p, ec); ec.clear(); fs::rename(tmp, p, ec); }
    if (ec) { if (error) *error = "cannot write " + p.string(); return false; }
    return true;
}

std::uint32_t rd32(const std::string& s, std::size_t i) {
    return static_cast<std::uint32_t>(static_cast<unsigned char>(s[i])) | static_cast<std::uint32_t>(static_cast<unsigned char>(s[i + 1])) << 8 |
           static_cast<std::uint32_t>(static_cast<unsigned char>(s[i + 2])) << 16 | static_cast<std::uint32_t>(static_cast<unsigned char>(s[i + 3])) << 24;
}
std::uint16_t rd16(const std::string& s, std::size_t i) {
    return static_cast<std::uint16_t>(static_cast<unsigned char>(s[i]) | static_cast<unsigned char>(s[i + 1]) << 8);
}

}  // namespace

const char* DebriefItem::kindLabel() const {
    switch (kind) {
        case Kind::Fault: return "Fault";
        case Kind::Critical: return "CRITICAL";
        case Kind::Advisory: return "Advisory";
        case Kind::StationNote: return "Note (live)";
        default: return "Debrief note";
    }
}

int Debrief::nextFault(double t) const {
    for (std::size_t i = 0; i < items.size(); ++i) if (items[i].isFault() && items[i].t > t + 1e-6) return static_cast<int>(i);
    return -1;
}
int Debrief::prevFault(double t) const {
    for (std::size_t i = items.size(); i-- > 0;) if (items[i].isFault() && items[i].t < t - 1e-6) return static_cast<int>(i);
    return -1;
}

const ReplaySample* sampleNear(const std::vector<ReplaySample>& path, double t) {
    if (path.empty()) return nullptr;
    auto it = std::upper_bound(path.begin(), path.end(), t, [](double v, const ReplaySample& s) { return v < s.t; });
    if (it == path.begin()) return &path.front();
    return &*(it - 1);
}

Debrief buildDebrief(const Json& events, const Json& stationNotes, const Json& debriefNotes, const std::vector<ReplaySample>* path) {
    Debrief d;
    for (auto& e : events.items()) {
        DebriefItem it;
        it.t = e.get("t", 0.0);
        it.rule = e.get("rule", ""); it.text = e.get("message", it.rule.c_str());
        it.penalty = e.get("penalty", 0.0);
        bool crit = e.getBool("critical", false);
        it.kind = crit ? DebriefItem::Kind::Critical : it.penalty > 0 ? DebriefItem::Kind::Fault : DebriefItem::Kind::Advisory;
        d.items.push_back(it);
    }
    for (auto& n : stationNotes.items()) {
        DebriefItem it; it.kind = DebriefItem::Kind::StationNote;
        it.t = n.get("t", 0.0); it.text = n.get("text", "");
        d.items.push_back(it);
    }
    for (auto& n : debriefNotes.items()) {
        DebriefItem it; it.kind = DebriefItem::Kind::DebriefNote;
        it.t = n.get("t", 0.0); it.text = n.get("text", ""); it.noteId = n.get("id", "");
        it.by = n.get("by_name", n.get("by", "").c_str());
        it.hasAudio = !n.get("audio", "").empty();
        it.audioSeconds = n.get("audio_s", 0.0);
        d.items.push_back(it);
    }
    std::stable_sort(d.items.begin(), d.items.end(), [](const DebriefItem& a, const DebriefItem& b) { return a.t < b.t; });
    std::map<std::string, std::size_t> groupIdx;
    int n = 0;
    double pathEnd = path && !path->empty() ? path->back().t : -1;
    for (auto& it : d.items) {
        if (path && it.t <= pathEnd + 1e-6) {
            if (const ReplaySample* s = sampleNear(*path, it.t)) { it.havePos = true; it.x = s->x; it.y = s->y; }
        }
        if (it.isNote()) { ++d.noteCount; continue; }
        if (!it.isFault()) continue;
        it.number = ++n;
        ++d.faultCount;
        if (it.kind == DebriefItem::Kind::Critical) ++d.criticalCount;
        d.penaltyTotal += it.penalty;
        std::string key = it.rule.empty() ? it.text : it.rule;
        auto g = groupIdx.find(key);
        if (g == groupIdx.end()) {
            FaultGroup fg; fg.rule = key; fg.example = it.text; fg.firstT = it.t;
            groupIdx[key] = d.faults.size();
            d.faults.push_back(fg);
            g = groupIdx.find(key);
        }
        FaultGroup& fg = d.faults[g->second];
        ++fg.count; fg.penalty += it.penalty; fg.critical += it.kind == DebriefItem::Kind::Critical;
    }
    std::stable_sort(d.faults.begin(), d.faults.end(), [](const FaultGroup& a, const FaultGroup& b) {
        if (a.critical != b.critical) return a.critical > b.critical;
        if (a.penalty != b.penalty) return a.penalty > b.penalty;
        return a.count > b.count;
    });
    return d;
}

Debrief buildDebrief(const SessionRecord& rec, const std::vector<ReplaySample>* path) {
    return buildDebrief(rec.events, rec.notes, rec.debrief, path);
}

// ------------------------------------------------------------------ WAV and base64

std::string encodeWav(const std::vector<std::int16_t>& pcm, int rate) {
    std::string o;
    auto u32 = [&](std::uint32_t v) { for (int i = 0; i < 4; ++i) o += static_cast<char>((v >> (8 * i)) & 0xff); };
    auto u16 = [&](std::uint16_t v) { o += static_cast<char>(v & 0xff); o += static_cast<char>(v >> 8); };
    std::uint32_t data = static_cast<std::uint32_t>(pcm.size() * 2);
    o += "RIFF"; u32(36 + data); o += "WAVE";
    o += "fmt "; u32(16); u16(1); u16(1); u32(static_cast<std::uint32_t>(rate)); u32(static_cast<std::uint32_t>(rate) * 2); u16(2); u16(16);
    o += "data"; u32(data);
    for (std::int16_t s : pcm) u16(static_cast<std::uint16_t>(s));
    return o;
}

bool looksLikeWav(const std::string& b) {
    return b.size() >= 44 && b.compare(0, 4, "RIFF") == 0 && b.compare(8, 4, "WAVE") == 0;
}

double wavSeconds(const std::string& b) {
    if (!looksLikeWav(b)) return 0;
    std::uint32_t byteRate = 0;
    std::size_t i = 12;
    while (i + 8 <= b.size()) {
        std::string id = b.substr(i, 4);
        std::uint32_t len = rd32(b, i + 4);
        if (id == "fmt " && i + 8 + 16 <= b.size()) {
            if (rd16(b, i + 8) != 1) return 0;   // PCM only
            byteRate = rd32(b, i + 16);
        } else if (id == "data") {
            if (!byteRate) return 0;
            std::size_t avail = std::min<std::size_t>(len, b.size() - (i + 8));
            return static_cast<double>(avail) / byteRate;
        }
        i += 8 + len + (len & 1);
    }
    return 0;
}

static const char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string base64Encode(const std::string& in) {
    std::string o;
    o.reserve((in.size() + 2) / 3 * 4);
    std::size_t i = 0;
    for (; i + 2 < in.size(); i += 3) {
        std::uint32_t v = static_cast<unsigned char>(in[i]) << 16 | static_cast<unsigned char>(in[i + 1]) << 8 | static_cast<unsigned char>(in[i + 2]);
        o += kB64[v >> 18]; o += kB64[(v >> 12) & 63]; o += kB64[(v >> 6) & 63]; o += kB64[v & 63];
    }
    if (i < in.size()) {
        std::uint32_t v = static_cast<unsigned char>(in[i]) << 16;
        if (i + 1 < in.size()) v |= static_cast<unsigned char>(in[i + 1]) << 8;
        o += kB64[v >> 18]; o += kB64[(v >> 12) & 63];
        o += i + 1 < in.size() ? kB64[(v >> 6) & 63] : '=';
        o += '=';
    }
    return o;
}

bool base64Decode(const std::string& in, std::string* out) {
    int map[256];
    std::fill(std::begin(map), std::end(map), -1);
    for (int i = 0; i < 64; ++i) map[static_cast<unsigned char>(kB64[i])] = i;
    out->clear();
    std::uint32_t acc = 0; int bits = 0; int pad = 0;
    for (char ch : in) {
        if (ch == '=') { ++pad; continue; }
        if (ch == '\n' || ch == '\r' || ch == ' ') continue;
        int v = map[static_cast<unsigned char>(ch)];
        if (v < 0 || pad) return false;
        acc = (acc << 6) | static_cast<std::uint32_t>(v); bits += 6;
        if (bits >= 8) { bits -= 8; *out += static_cast<char>((acc >> bits) & 0xff); }
    }
    return pad <= 2;
}

// ------------------------------------------------------------------ records: debrief notes

static fs::path debriefAudioPath(const std::string& dir, const std::string& sessionId, const std::string& noteId) {
    return fs::path(dir) / "debrief" / sessionId / (noteId + ".wav");
}

std::string RecordsDb::addDebriefNote(const std::string& sessionId, double t, const std::string& text, const std::string& wav, std::string* error) {
    if (!wav.empty() && (!looksLikeWav(wav) || wavSeconds(wav) <= 0)) { if (error) *error = "the voice note is not a PCM WAV recording"; return ""; }
    if (wav.size() > kMaxDebriefAudioBytes) { if (error) *error = "the voice note is too long (2 minutes at most)"; return ""; }
    std::string clean;
    for (char c : text) clean += (c == '\n' || c == '\r' || c == '\t') ? ' ' : c;
    while (!clean.empty() && clean.back() == ' ') clean.pop_back();
    if (clean.size() > 1000) clean.resize(1000);
    if (clean.empty() && wav.empty()) { if (error) *error = "type a note or record a voice note first"; return ""; }
    if (!(t >= 0) || t > 1e6) { if (error) *error = "bad time"; return ""; }
    if (isRemote()) {
        Json req = Json::object(); req["op"] = "add_debrief_note"; req["session"] = sessionId; req["t"] = t; req["text"] = clean;
        if (!wav.empty()) req["audio"] = base64Encode(wav);
        Json rep;
        if (!remoteCall(req, &rep, error)) return "";
        sync(nullptr);
        return rep.get("id", "");
    }
    if (!require(Perm::RunSessions, error)) return "";
    SessionRecord* s = nullptr;
    for (auto& r : sessions_) if (r.id == sessionId) s = &r;
    if (!s) { if (error) *error = "no such session " + sessionId; return ""; }
    std::string id;
    for (int n = static_cast<int>(s->debrief.size()) + 1;; ++n) {
        id = "n" + std::to_string(n);
        bool used = false;
        for (auto& e : s->debrief.items()) used = used || e.get("id", "") == id;
        if (!used) break;
    }
    Json note = Json::object();
    note["id"] = id; note["t"] = std::round(t * 100) / 100; note["text"] = clean;
    note["by"] = actor_;
    if (const UserAccount* u = currentUser()) note["by_name"] = u->displayName();
    note["at"] = nowLocal();
    if (!wav.empty()) {
        fs::path p = debriefAudioPath(dir_, s->id, id);
        if (!writeBytes(p, wav, error)) return "";
        note["audio"] = "debrief/" + s->id + "/" + id + ".wav";
        note["audio_s"] = std::round(wavSeconds(wav) * 10) / 10;
    }
    SessionRecord n = *s;
    Json arr = n.debrief.isArray() ? n.debrief : Json::array();
    arr.push(note);
    n.debrief = arr;
    if (!writeSession(n, error)) return "";
    *s = n;
    touchSession(s->id);
    audit("debrief_note", s->id, id + (wav.empty() ? "" : " (voice)") + " at " + fmtd("%.1f", t) + " s");
    return id;
}

bool RecordsDb::removeDebriefNote(const std::string& sessionId, const std::string& noteId, std::string* error) {
    if (isRemote()) {
        Json req = Json::object(); req["op"] = "remove_debrief_note"; req["session"] = sessionId; req["id"] = noteId;
        return remoteCall(req, nullptr, error) && sync(error);
    }
    if (!require(Perm::RunSessions, error)) return false;
    for (auto& s : sessions_) {
        if (s.id != sessionId) continue;
        Json keep = Json::array(); Json gone;
        for (auto& e : s.debrief.items()) { if (e.get("id", "") == noteId && gone.isNull()) gone = e; else keep.push(e); }
        if (gone.isNull()) { if (error) *error = "no such debrief note"; return false; }
        if (gone.get("by", "") != actor_ && !can(Perm::SignOffSessions)) {
            if (error) *error = "only the instructor who added this note, or a chief instructor, may remove it";
            return false;
        }
        SessionRecord n = s; n.debrief = keep;
        if (!writeSession(n, error)) return false;
        if (!gone.get("audio", "").empty() && validNoteId(noteId)) { std::error_code ec; fs::remove(debriefAudioPath(dir_, s.id, noteId), ec); }
        s = n;
        touchSession(s.id);
        audit("debrief_note_removed", s.id, noteId);
        return true;
    }
    if (error) *error = "no such session " + sessionId;
    return false;
}

std::string RecordsDb::loadDebriefAudio(const std::string& sessionId, const std::string& noteId) const {
    if (!validNoteId(noteId)) return "";
    const SessionRecord* s = findSession(sessionId);
    if (!s) return "";
    bool has = false;
    for (auto& e : s->debrief.items()) has = has || (e.get("id", "") == noteId && !e.get("audio", "").empty());
    if (!has) return "";
    if (isRemote()) {
        Json req = Json::object(); req["op"] = "debrief_audio"; req["session"] = sessionId; req["id"] = noteId;
        Json rep; std::string bytes;
        if (!const_cast<RecordsDb*>(this)->remoteCall(req, &rep, nullptr) || !base64Decode(rep.get("audio", ""), &bytes)) return "";
        return bytes;
    }
    std::ifstream f(debriefAudioPath(dir_, s->id, noteId), std::ios::binary);
    if (!f) return "";
    std::ostringstream o; o << f.rdbuf();
    return o.str();
}

// ------------------------------------------------------------------ PDF handout

bool exportDebriefPdf(const SessionRecord& rec, const Debrief& d, const std::vector<ReplaySample>& path,
                      const Trainee* trainee, const std::string& file) {
    PdfDoc doc;
    doc.footer = "IDS session debrief  |  " + rec.id;
    doc.start();
    PdfWriter& w = doc.w;
    const double M = doc.margin, W = PdfWriter::kWidth - 2 * M;
    w.text(M, doc.y + 16, 16, "Session debrief", true, 0.12, 0.16, 0.35);
    doc.y += 24;
    std::string who = trainee ? trainee->displayName() : (rec.traineeId.empty() ? std::string("(no trainee)") : rec.traineeId);
    doc.para(who + "   |   " + (rec.lessonTitle.empty() ? rec.lesson : rec.lessonTitle) + "   |   " + rec.vehicleName, 10, true);
    doc.para("Driven " + rec.startedAt + (rec.station.empty() ? "" : " at " + rec.station) + (rec.instructor.empty() ? "" : ", instructor " + rec.instructor) +
             ".  Score " + fmtd("%.1f", rec.score) + " (pass mark " + fmtd("%.0f", rec.passMark) + "): " + (rec.passed ? "PASS" : "FAIL") +
             (rec.finished ? "" : " (not finished)") + ".", 9.5);
    doc.para(std::to_string(d.faultCount) + " fault" + (d.faultCount == 1 ? "" : "s") + " (" + std::to_string(d.criticalCount) + " critical, " +
             fmtd("%.0f", d.penaltyTotal) + " penalty points), " + std::to_string(d.noteCount) + " instructor note" + (d.noteCount == 1 ? "" : "s") + ".", 9.5);

    // ---- map of the driven path
    doc.heading("Route and faults");
    double mapH = 300;
    doc.need(mapH + 10);
    double mx = M, my = doc.y, mw = W;
    w.box(mx, my, mw, mapH, 0.96, 0.96, 0.95);
    w.line(mx, my, mx + mw, my, 0.5, 0.6); w.line(mx, my + mapH, mx + mw, my + mapH, 0.5, 0.6);
    w.line(mx, my, mx, my + mapH, 0.5, 0.6); w.line(mx + mw, my, mx + mw, my + mapH, 0.5, 0.6);
    if (path.size() >= 2) {
        double x0 = 1e30, x1 = -1e30, y0 = 1e30, y1 = -1e30;
        for (auto& s : path) { x0 = std::min<double>(x0, s.x); x1 = std::max<double>(x1, s.x); y0 = std::min<double>(y0, s.y); y1 = std::max<double>(y1, s.y); }
        double span = std::max({x1 - x0, (y1 - y0) * mw / mapH, 20.0});
        double scale = (mw - 40) / span;
        double cx = (x0 + x1) / 2, cy = (y0 + y1) / 2;
        auto P = [&](double x, double y) { return std::pair<double, double>{mx + mw / 2 + (x - cx) * scale, my + mapH / 2 - (y - cy) * scale}; };
        std::size_t step = std::max<std::size_t>(1, path.size() / 1500);
        auto prev = P(path[0].x, path[0].y);
        for (std::size_t i = step; i < path.size(); i += step) {
            auto q = P(path[i].x, path[i].y);
            w.line(prev.first, prev.second, q.first, q.second, 1.6, 0.2, 0.35, 0.65);
            prev = q;
        }
        auto st = P(path.front().x, path.front().y), en = P(path.back().x, path.back().y);
        w.box(st.first - 4, st.second - 4, 8, 8, 0.1, 0.6, 0.25); w.text(st.first + 6, st.second - 5, 8, "Start", true, 0.1, 0.45, 0.2);
        w.box(en.first - 4, en.second - 4, 8, 8, 0.15, 0.15, 0.15); w.text(en.first + 6, en.second - 5, 8, "Finish", true, 0.15, 0.15, 0.15);
        int noteNo = 0;
        for (auto& it : d.items) {
            if (!it.havePos || it.kind == DebriefItem::Kind::Advisory) continue;
            auto q = P(it.x, it.y);
            std::string label;
            double r = 0.9, g = 0.55, b = 0.1;
            if (it.kind == DebriefItem::Kind::Critical) { r = 0.8; g = 0.1; b = 0.1; label = std::to_string(it.number); }
            else if (it.kind == DebriefItem::Kind::Fault) label = std::to_string(it.number);
            else { r = 0.25; g = 0.4; b = 0.85; label = "N" + std::to_string(++noteNo); }
            w.box(q.first - 3, q.second - 3, 6, 6, r, g, b);
            if (it.isNote()) w.text(q.first - 5 - PdfWriter::textWidth(label, 7.5, true), q.second - 3, 7.5, label, true, r, g, b);   // notes left, faults right
            else w.text(q.first + 5, q.second + 9, 7.5, label, true, r, g, b);
        }
        // scale bar
        double bar = 10;
        for (double c : {10.0, 20.0, 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0}) if (c * scale < mw * 0.25) bar = c;
        double bx = mx + 12, by = my + mapH - 12;
        w.line(bx, by, bx + bar * scale, by, 1.5, 0.2);
        w.text(bx, by - 4, 7.5, fmtd("%.0f m", bar), false, 0.2, 0.2, 0.2);
        w.text(mx + mw - 150, my + mapH - 8, 7, "orange/red: faults   blue: notes", false, 0.35, 0.35, 0.35);
    } else {
        w.text(mx + 12, my + 20, 9, "No replay stored for this session: positions are not available.", false, 0.4, 0.4, 0.4);
    }
    doc.y += mapH + 10;

    // ---- speed trace with fault marks
    if (path.size() >= 2) {
        double ch = 90;
        doc.need(ch + 24);
        w.text(M, doc.y + 9, 9, "Speed (km/h) through the run, faults marked", true, 0.2, 0.2, 0.2);
        doc.y += 14;
        double cy0 = doc.y, t0 = path.front().t, t1 = std::max<double>(path.back().t, t0 + 1.0), vmax = 20;
        for (auto& s : path) vmax = std::max<double>(vmax, s.speedKph);
        vmax = std::ceil(vmax / 10) * 10;
        w.line(M, cy0 + ch, M + W, cy0 + ch, 0.5, 0.5);
        w.line(M, cy0, M, cy0 + ch, 0.5, 0.5);
        w.text(M + 3, cy0 + 8, 7, fmtd("%.0f", vmax), false, 0.4, 0.4, 0.4);
        auto X = [&](double t) { return M + (t - t0) / (t1 - t0) * W; };
        auto Y = [&](double v) { return cy0 + ch - v / vmax * ch; };
        for (auto& it : d.items) {
            if (!it.isFault()) continue;
            bool c = it.kind == DebriefItem::Kind::Critical;
            w.line(X(it.t), cy0, X(it.t), cy0 + ch, 0.6, c ? 0.8 : 0.9, c ? 0.1 : 0.55, 0.1);
            w.text(X(it.t) + 1.5, cy0 + 7, 6.5, std::to_string(it.number), true, c ? 0.8 : 0.9, c ? 0.1 : 0.55, 0.1);
        }
        std::size_t step = std::max<std::size_t>(1, path.size() / 800);
        for (std::size_t i = step; i < path.size(); i += step)
            w.line(X(path[i - step].t), Y(path[i - step].speedKph), X(path[i].t), Y(path[i].speedKph), 1.0, 0.15, 0.15, 0.2);
        w.text(M + W - 40, cy0 + ch + 9, 7, clock(t1 - t0), false, 0.4, 0.4, 0.4);
        w.text(M, cy0 + ch + 9, 7, "0:00", false, 0.4, 0.4, 0.4);
        doc.y += ch + 16;
    }

    // ---- debrief points
    doc.heading("Debrief points");
    std::vector<std::vector<std::string>> rows;
    int noteNo = 0;
    for (auto& it : d.items) {
        if (it.kind == DebriefItem::Kind::Advisory) continue;
        std::string no = it.isFault() ? std::to_string(it.number) : "N" + std::to_string(++noteNo);
        std::string detail = it.text;
        if (it.hasAudio) detail += (detail.empty() ? "" : "  ") + std::string("[voice note ") + fmtd("%.0f s", it.audioSeconds) + "]";
        std::string pts = it.isFault() ? fmtd("%.0f", it.penalty) : "";
        rows.push_back({no, clock(it.t), it.kindLabel(), detail, pts, it.by});
    }
    if (rows.empty()) doc.para("No faults and no notes: a clean run.", 9.5);
    else doc.table({0.06, 0.08, 0.13, 0.53, 0.06, 0.14}, {"#", "Time", "Type", "What happened / note", "Pts", "By"}, rows);

    if (!d.faults.empty()) {
        doc.need(34 + 14 * (std::min<std::size_t>(d.faults.size(), 4) + 1));
        doc.heading("Faults by rule");
        std::vector<std::vector<std::string>> fr;
        for (auto& g : d.faults) fr.push_back({faultLabel(g.rule), std::to_string(g.count), std::to_string(g.critical), fmtd("%.0f", g.penalty), clock(g.firstT), g.example});
        doc.table({0.2, 0.08, 0.08, 0.08, 0.09, 0.47}, {"Rule", "Count", "Critical", "Points", "First", "Example"}, fr);
    }
    if (!rec.remarks.empty()) { doc.need(60); doc.heading("Instructor remarks"); doc.para(rec.remarks); }
    doc.need(60);
    doc.y += 18;
    w.text(M, doc.y, 9, "Trainee: ______________________________", false);
    w.text(M + W / 2, doc.y, 9, "Instructor: ______________________________", false);
    doc.y += 14;
    w.text(M, doc.y, 7.5, "Signatures confirm the debrief was given; they do not change the assessed score.", false, 0.4, 0.4, 0.4);
    doc.y += 8;
    doc.para(kDisclaimer, 7.5, false, 0.4, 0.4, 0.4);
    return w.save(file);
}

}  // namespace ids
