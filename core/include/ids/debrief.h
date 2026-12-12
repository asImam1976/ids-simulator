// IDS Engine - after-action debrief of a saved session.
//
// A debrief puts every fault of a run on the map and the timeline, numbered in time order, next to
// the notes the instructor typed during the run and the debrief notes (text or a short voice
// recording) added afterwards while going through the replay with the trainee. Debrief notes are
// stored with the session record (SessionRecord::debrief, voice files under
// <records>/debrief/<session>/); they never change the score or the replay.
//
// Positions come from the replay re-simulation (ReplayPlayer samples), so a debrief can be drawn
// for any session that has a stored replay. The PDF is a handout for the trainee's file.
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "ids/json.h"
#include "ids/records.h"
#include "ids/replay_player.h"

namespace ids {

struct DebriefItem {
    enum class Kind { Fault, Critical, Advisory, StationNote, DebriefNote };
    Kind kind = Kind::Fault;
    double t = 0;                 // session time, s
    int number = 0;               // faults (incl. critical) are numbered 1..n in time order; 0 otherwise
    std::string rule, text;       // rule id (events) and the message or note text
    double penalty = 0;
    std::string noteId, by;       // debrief notes: id and who added it
    bool hasAudio = false;
    double audioSeconds = 0;
    bool havePos = false;
    float x = 0, y = 0;           // world position at t (from the replay)
    bool isFault() const { return kind == Kind::Fault || kind == Kind::Critical; }
    bool isNote() const { return kind == Kind::StationNote || kind == Kind::DebriefNote; }
    const char* kindLabel() const;   // "Fault", "CRITICAL", "Advisory", "Note (live)", "Debrief note"
};

struct FaultGroup {               // faults of one rule, most penalty first
    std::string rule, example;    // example = the first message of that rule
    int count = 0, critical = 0;
    double penalty = 0, firstT = 0;
};

struct Debrief {
    std::vector<DebriefItem> items;   // time order
    std::vector<FaultGroup> faults;
    int faultCount = 0, criticalCount = 0, noteCount = 0;
    double penaltyTotal = 0;
    // Index of the first fault strictly after / before time t (-1 if none).
    int nextFault(double t) const;
    int prevFault(double t) const;
};

// Build the debrief. `events` are the assessment events (the replay's own report, or rec.events when
// there is no replay); `path` gives positions and may be null or still growing (items past its end
// have havePos = false).
Debrief buildDebrief(const Json& events, const Json& stationNotes, const Json& debriefNotes,
                     const std::vector<ReplaySample>* path);
Debrief buildDebrief(const SessionRecord& rec, const std::vector<ReplaySample>* path);

// Nearest sample at or before t (samples are in time order); null if none.
const ReplaySample* sampleNear(const std::vector<ReplaySample>& path, double t);

// One-page-or-more PDF handout: map of the driven path with the numbered faults and notes, a speed
// trace with fault marks, the debrief points, faults by rule and the remarks. `trainee` may be null.
bool exportDebriefPdf(const SessionRecord& rec, const Debrief& d, const std::vector<ReplaySample>& path,
                      const Trainee* trainee, const std::string& file);

// ---- voice notes: 16-bit PCM mono WAV
std::string encodeWav(const std::vector<std::int16_t>& pcm, int sampleRate);
// Seconds of audio in a WAV (0 if it is not a PCM WAV this code understands).
double wavSeconds(const std::string& wav);
bool looksLikeWav(const std::string& bytes);
static constexpr std::size_t kMaxDebriefAudioBytes = 4u * 1024u * 1024u;   // ~2 min at 16 kHz

std::string base64Encode(const std::string& bytes);
bool base64Decode(const std::string& text, std::string* out);

}  // namespace ids
