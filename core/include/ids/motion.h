// IDS Engine - motion platform output: classical washout motion cueing and a vendor-neutral UDP feed.
//
// Off by default. A station enables it with `--motion CONFIG.json` (docs/MOTION.md). The cueing turns
// the trainee vehicle's specific force and angular velocity into a platform pose (surge, sway, heave,
// roll, pitch, yaw) that stays inside the platform's travel: high-pass (washout) filters give the
// onset of each acceleration and bring the platform back to centre, and tilt coordination holds a
// low-passed, rate-limited tilt so that gravity stands in for sustained acceleration.
//
// The pose, the platform-normalised pose and the raw vehicle motion go out over UDP as the binary
// `IDSM` packet (fixed float offsets, readable by motion software with a custom UDP source such as
// FlyPT Mover, or by a vendor plugin) and/or as a configurable text line. Nothing here is specific
// to one platform vendor.
//
// Pose convention (platform frame = vehicle body frame, x forward, y left, z up):
//   surge + forward, sway + left, heave + up [m]; roll + right side down, pitch + nose up,
//   yaw + nose left [rad]. Roll and pitch use the same signs as the vehicle telemetry.
#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include "ids/json.h"
#include "ids/net.h"

namespace ids {

enum MotionDof { kSurge = 0, kSway, kHeave, kRoll, kPitch, kYaw, kMotionDofs };
const char* motionDofName(int dof);

// One translational washout channel (surge, sway or heave).
struct TranslationChannel {
    double scale = 0.5;          // gain on the vehicle specific force (after the input clamp)
    double hpOmega = 2.5;        // 2nd-order high-pass natural frequency [rad/s]
    double hpZeta = 1.0;         // 2nd-order high-pass damping ratio
    double returnOmega = 0.4;    // extra 1st-order high-pass that returns the platform to centre [rad/s]
};

// One rotational channel (roll, pitch or yaw) driven by the vehicle's angular velocity.
struct RotationChannel {
    double scale = 0.5;
    double hpOmega = 1.0;        // 2nd-order high-pass on the angular rate [rad/s]
    double hpZeta = 1.0;
};

struct MotionOutputSpec {
    std::string format = "idsm";   // "idsm" (binary) or "text"
    std::string host = "127.0.0.1";
    int port = 4123;
    // text format only
    std::vector<std::string> fields;   // field names, see motionFieldNames()
    std::string separator = ",", prefix, suffix = "\n";
    int decimals = 3;
};

struct MotionConfig {
    std::string name = "generic";      // free text: the platform this file is tuned for
    std::string tuningStatus = "PLACEHOLDER";
    int slot = 0;                      // trainee vehicle (driver slot) this platform follows
    double rateHz = 100;               // packet rate (the cueing always runs at 100 Hz)
    std::array<bool, kMotionDofs> enabled{{true, true, true, true, true, true}};
    std::array<double, kMotionDofs> limit{{0.10, 0.10, 0.08, 0.2618, 0.2618, 0.2618}};   // m, m, m, rad x3 (15 deg)
    std::array<bool, kMotionDofs> invert{{false, false, false, false, false, false}};
    std::array<TranslationChannel, 3> trans{{TranslationChannel{}, TranslationChannel{}, TranslationChannel{0.5, 4.0, 1.0, 1.0}}};
    std::array<RotationChannel, 3> rot{{RotationChannel{}, RotationChannel{}, RotationChannel{0.3, 1.0, 1.0}}};
    // tilt coordination (sustained surge/sway acceleration shown as pitch/roll)
    bool tiltCoordination = true;
    double tiltScale = 0.5;            // gain on the low-passed specific force
    double tiltOmega = 5.0;            // 2nd-order low-pass [rad/s]
    double tiltZeta = 1.0;
    double tiltRateLimit = 0.0524;     // [rad/s] (3 deg/s, below the usual tilt perception threshold)
    double tiltMax = 0.1745;           // [rad] (10 deg)
    double inputLowpassHz = 10;        // pre-filter on the vehicle signals (removes chassis buzz)
    double inputClampG = 1.0;          // vehicle specific force is clamped to this (crash spikes) [g]
    double roadFeel = 0.5;             // high-passed suspension movement added to heave (0 = off)
    double softLimit = 0.9;            // soft (tanh) saturation starts at this fraction of each limit
    double startRampS = 3.0;           // seconds to fade in from neutral
    double stopRampS = 1.5;            // seconds to fade out to neutral (pause, e-stop, input fault)
    double settleS = 1.0;              // after a lesson load/reset or a teleport, hold neutral this long
    std::vector<MotionOutputSpec> outputs;

    static MotionConfig fromJson(const Json& j, std::string* error = nullptr);
    static MotionConfig loadFile(const std::string& path, std::string* error = nullptr);
};

struct MotionInput {
    double specificForce[3] = {0, 0, 9.80665};   // body frame [m/s^2], (0, 0, g) at rest
    double angularVelocity[3] = {0, 0, 0};       // body frame [rad/s]
    double suspension = 0;                       // mean suspension compression [m] (road feel)
};

// The washout filters. Deterministic: step() with the same inputs gives the same poses.
class MotionCueing {
public:
    explicit MotionCueing(const MotionConfig& cfg = MotionConfig{});
    void reset();
    // Advance by dt. With active = false the inputs are ignored and the pose fades to neutral.
    void step(double dt, const MotionInput& in, bool active);
    const std::array<double, kMotionDofs>& pose() const { return pose_; }   // m / rad, inside the limits, before fade and invert
    std::array<double, kMotionDofs> output() const;                        // what is sent: pose x fade, with axis inversion
    std::array<double, kMotionDofs> normalized() const;                    // output / limit, -1..1
    double gain() const { return gain_; }        // 0 neutral .. 1 fully cueing
    double tiltPitch() const { return tilt_[1]; }
    double tiltRoll() const { return tilt_[0]; }
    const MotionConfig& config() const { return cfg_; }

    struct Biquad {   // Tustin-discretised 2nd-order section
        double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, x1 = 0, x2 = 0, y1 = 0, y2 = 0, dt = -1;
        double run(double x) { double y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2; x2 = x1; x1 = x; y2 = y1; y1 = y; return y; }
        void clear() { x1 = x2 = y1 = y2 = 0; }
    };
    struct FirstOrder {
        double b0 = 1, b1 = 0, a1 = 0, x1 = 0, y1 = 0, dt = -1;
        double run(double x) { double y = b0 * x + b1 * x1 - a1 * y1; x1 = x; y1 = y; return y; }
        void clear() { x1 = y1 = 0; }
    };

private:
    void design(double dt);
    MotionConfig cfg_;
    double dt_ = -1;
    std::array<FirstOrder, 7> pre_;              // input low-pass: f x/y/z, w x/y/z, suspension
    std::array<Biquad, 3> transHp_;              // surge, sway, heave
    std::array<FirstOrder, 3> transRet_;
    std::array<double, 3> vel_{}, pos_{};        // translational integrators
    std::array<Biquad, 3> rotHp_;                // roll, pitch, yaw rates
    std::array<double, 3> ang_{};
    std::array<Biquad, 2> tiltLp_;               // sway -> roll, surge -> pitch
    std::array<double, 2> tilt_{};
    Biquad roadHp_;
    std::array<double, kMotionDofs> pose_{};
    double gain_ = 0, held_ = 0;
    bool primed_ = false;
};

#pragma pack(push, 1)
// Binary motion packet (little-endian, packed, 116 bytes). After the 12-byte header every field is a
// 4-byte float, so motion software that reads floats at fixed offsets can use any of them.
struct MotionPacketV1 {
    char magic[4];             // "IDSM"
    std::uint32_t sequence;
    std::uint32_t status;      // bit0 paused, bit1 e-stop, bit2 lesson finished, bit3 input fault, bit4 fading, bit5 station closing
    float time;                // simulation time [s]
    float pose[6];             // surge, sway, heave [m]; roll, pitch, yaw [rad] (cued, inside the limits)
    float normalized[6];       // pose / limit, -1..1
    float specificForce[3];    // vehicle, body frame, filtered, not scaled [m/s^2]
    float angularVelocity[3];  // vehicle, body frame [rad/s]
    float vehicleAttitude[3];  // vehicle roll, pitch, yaw [rad]
    float speed;               // [m/s]
    float engineRpm;
    float gear;                // -1 R, 0 N, 1..n
    float gain;                // 0 neutral .. 1 fully cueing
};
#pragma pack(pop)
static_assert(sizeof(MotionPacketV1) == 116, "MotionPacketV1 layout");

// Everything one packet needs, gathered by the Session each tick.
struct MotionFrame {
    std::uint32_t status = 0;
    double time = 0;
    MotionInput input;
    double attitude[3] = {0, 0, 0};   // vehicle roll, pitch, yaw [rad]
    double speed = 0, engineRpm = 0;
    int gear = 0;
};

const std::vector<std::string>& motionFieldNames();
// Text line for one output spec (fields in order, separated, prefixed and suffixed).
std::string motionTextLine(const MotionOutputSpec& spec, const MotionCueing& cue, const MotionFrame& f, std::uint32_t seq);
MotionPacketV1 motionPacket(const MotionCueing& cue, const MotionFrame& f, std::uint32_t seq);

// One platform: the cueing plus its UDP outputs, stepped at a fixed 100 Hz.
class MotionLink {
public:
    explicit MotionLink(const MotionConfig& cfg);
    ~MotionLink();                      // sends one "station closing" packet at neutral
    bool open(std::string* error = nullptr);
    void step(double dt, const MotionFrame& f, bool active);   // filters + send when due
    const MotionCueing& cueing() const { return cue_; }
    const MotionConfig& config() const { return cfg_; }
    std::uint32_t sent() const { return seq_; }

private:
    void send(const MotionFrame& f, const MotionCueing* cue);
    MotionConfig cfg_;
    MotionCueing cue_;
    std::vector<std::unique_ptr<UdpSocket>> socks_;
    MotionFrame last_;
    double sendAccum_ = 0;
    std::uint32_t seq_ = 0;
};

}  // namespace ids
