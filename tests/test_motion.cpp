// IDS Engine - tests for the motion platform output (motion.h, docs/MOTION.md): washout cueing
// directions, return to centre, tilt-rate limit, platform limits under crash spikes, fade in/out,
// disabled axes, packet layout, text output, config errors, and the UDP feed from a real lesson.
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <random>
#include <string>
#include "ids/autodriver.h"
#include "ids/motion.h"
#include "ids/net.h"
#include "ids/session.h"

using namespace ids;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond, ...) do { if (cond) { ++g_pass; } else { ++g_fail; std::printf("  FAIL %s:%d: %s  ", __FILE__, __LINE__, #cond); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

static const std::string D = IDS_DATA_DIR;
static constexpr double dt = 0.01;

static MotionConfig cfg6() {
    std::string e;
    MotionConfig c = MotionConfig::loadFile(D + "/motion/generic_6dof.json", &e);
    CHECK(e.empty(), "generic_6dof.json: %s", e.c_str());
    return c;
}

static MotionInput accel(double ax, double ay = 0, double az = 0) {
    MotionInput in; in.specificForce[0] = ax; in.specificForce[1] = ay; in.specificForce[2] = kGravity + az; return in;
}

static void run(MotionCueing& c, const MotionInput& in, double seconds, bool active = true) {
    for (int i = 0, n = static_cast<int>(std::lround(seconds / dt)); i < n; ++i) c.step(dt, in, active);
}

static bool inside(const MotionCueing& c) {
    auto o = c.output();
    for (int d = 0; d < kMotionDofs; ++d) if (std::fabs(o[d]) > c.config().limit[d] + 1e-9 || !std::isfinite(o[d])) return false;
    return true;
}

static void testConfigs() {
    std::printf("config files\n");
    MotionConfig c = cfg6();
    CHECK(c.outputs.size() == 1 && c.outputs[0].format == "idsm" && c.outputs[0].port == 4123, "outputs");
    CHECK(std::fabs(c.limit[kRoll] - deg2rad(15)) < 1e-9 && std::fabs(c.limit[kSurge] - 0.10) < 1e-12, "limits");
    std::string e;
    MotionConfig two = MotionConfig::loadFile(D + "/motion/generic_2dof.json", &e);
    CHECK(e.empty(), "generic_2dof.json: %s", e.c_str());
    CHECK(!two.enabled[kSurge] && !two.enabled[kYaw] && two.enabled[kPitch] && two.outputs.size() == 2, "2dof axes");

    e.clear(); MotionConfig::fromJson(Json::parse("{\"axes\":{}}"), &e);
    CHECK(!e.empty(), "no outputs must be an error");
    e.clear(); MotionConfig::fromJson(Json::parse("{\"outputs\":[{\"format\":\"text\",\"port\":5000,\"fields\":[\"surge\",\"warp\"]}]}"), &e);
    CHECK(e.find("warp") != std::string::npos, "unknown field reported: %s", e.c_str());
    e.clear(); MotionConfig::fromJson(Json::parse("{\"outputs\":[{\"format\":\"xml\",\"port\":5000}]}"), &e);
    CHECK(!e.empty(), "bad format reported");
    e.clear(); MotionConfig::fromJson(Json::parse("{\"axes\":{\"roll\":{\"limit_deg\":0}},\"outputs\":[{\"port\":5000}]}"), &e);
    CHECK(!e.empty(), "zero limit reported");
}

static void testRest() {
    std::printf("at rest\n");
    MotionCueing c(cfg6());
    run(c, accel(0), 10);
    CHECK(c.gain() == 1.0, "faded in after 10 s (gain %.3f)", c.gain());
    double m = 0;
    for (double v : c.output()) m = std::max(m, std::fabs(v));
    CHECK(m < 1e-9, "no cue at rest (max %.3g)", m);
}

static void testSurge() {
    std::printf("sustained acceleration and braking\n");
    MotionConfig cfg = cfg6();
    cfg.startRampS = 0.05;
    MotionCueing c(cfg);
    run(c, accel(0), 1);
    MotionInput go = accel(0.3 * kGravity);
    double peakSurge = 0;
    for (int i = 0; i < 100; ++i) { c.step(dt, go, true); peakSurge = std::max(peakSurge, c.output()[kSurge]); }
    CHECK(peakSurge > 0.005, "surge onset forward (peak %.4f m)", peakSurge);
    CHECK(c.output()[kPitch] > 0 && c.output()[kPitch] <= deg2rad(3.0) + 0.02, "pitch nose up, tilt rate limited after 1 s (%.2f deg)", rad2deg(c.output()[kPitch]));
    run(c, go, 14);
    auto o = c.output();
    CHECK(std::fabs(o[kSurge]) < 0.01, "surge washed back toward centre (%.4f m)", o[kSurge]);
    double want = std::asin(cfg.tiltScale * 0.3);   // tilt coordination: gravity stands in for 0.15 g
    CHECK(std::fabs(o[kPitch] - want) < deg2rad(0.5), "sustained pitch %.2f deg, want %.2f", rad2deg(o[kPitch]), rad2deg(want));
    CHECK(inside(c), "inside limits");

    MotionCueing b(cfg);
    run(b, accel(0), 1);
    double minSurge = 0;
    for (int i = 0; i < 150; ++i) { b.step(dt, accel(-0.5 * kGravity), true); minSurge = std::min(minSurge, b.output()[kSurge]); }
    CHECK(minSurge < -0.005 && b.output()[kPitch] < 0, "braking: surge back, pitch nose down (%.4f m, %.2f deg)", minSurge, rad2deg(b.output()[kPitch]));
}

static void testTurn() {
    std::printf("cornering\n");
    MotionConfig cfg = cfg6(); cfg.startRampS = 0.05;
    MotionCueing c(cfg);
    run(c, accel(0), 1);
    MotionInput left = accel(0, 0.25 * kGravity); left.angularVelocity[2] = 0.3;   // turning left
    double peakSway = 0, peakYaw = 0;
    for (int i = 0; i < 300; ++i) { c.step(dt, left, true); peakSway = std::max(peakSway, c.output()[kSway]); peakYaw = std::max(peakYaw, c.output()[kYaw]); }
    run(c, left, 8);
    CHECK(peakSway > 0.003, "sway onset left (%.4f m)", peakSway);
    CHECK(peakYaw > 0.005 && std::fabs(c.output()[kYaw]) < 0.01, "yaw onset left then washed out (peak %.3f, now %.4f rad)", peakYaw, c.output()[kYaw]);
    CHECK(c.output()[kRoll] > deg2rad(3), "sustained roll right-side-down from tilt coordination (%.2f deg)", rad2deg(c.output()[kRoll]));
}

static void testLimitsAndSpikes() {
    std::printf("limits under crash spikes and noise\n");
    MotionConfig cfg = cfg6(); cfg.startRampS = 0.05;
    MotionCueing c(cfg);
    std::mt19937 rng(7);
    std::normal_distribution<double> n(0.0, 4.0);
    bool ok = true;
    for (int i = 0; i < 6000; ++i) {
        MotionInput in = accel(n(rng), n(rng), n(rng));
        for (double& w : in.angularVelocity) w = n(rng) * 0.3;
        in.suspension = n(rng) * 0.02;
        if (i % 997 == 0) { in.specificForce[0] = -40 * kGravity; in.specificForce[1] = 25 * kGravity; in.specificForce[2] = 30 * kGravity; }   // impacts
        c.step(dt, in, true);
        ok = ok && inside(c);
    }
    CHECK(ok, "every pose inside the platform limits");
    auto nrm = c.normalized();
    bool nok = true;
    for (double v : nrm) nok = nok && std::fabs(v) <= 1.0;
    CHECK(nok, "normalized within -1..1");
}

static void testFade() {
    std::printf("fade in, fade out, frozen while inactive\n");
    MotionConfig cfg = cfg6();
    MotionCueing c(cfg);
    MotionInput go = accel(0.3 * kGravity);
    run(c, go, 1.5);
    CHECK(c.gain() > 0.45 && c.gain() < 0.55, "half way through the 3 s start ramp (%.3f)", c.gain());
    run(c, go, 10);
    double pitch = c.output()[kPitch];
    CHECK(pitch > deg2rad(5), "cueing (%.2f deg)", rad2deg(pitch));
    run(c, go, 0.5, false);
    CHECK(c.output()[kPitch] < pitch && c.output()[kPitch] > 0, "fading out, not jumping (%.2f deg)", rad2deg(c.output()[kPitch]));
    run(c, go, cfg.stopRampS, false);
    double m = 0;
    for (double v : c.output()) m = std::max(m, std::fabs(v));
    CHECK(c.gain() == 0 && m == 0, "neutral after the stop ramp (gain %.3f, max %.3g)", c.gain(), m);
    // the largest step change of the output during a fade-in from a running vehicle is small
    double maxJump = 0; auto prev = c.output();
    for (int i = 0; i < 400; ++i) {
        c.step(dt, go, true);
        auto o = c.output();
        for (int d = 0; d < kMotionDofs; ++d) maxJump = std::max(maxJump, std::fabs(o[d] - prev[d]));
        prev = o;
    }
    CHECK(maxJump < 0.004, "no jolt when cueing resumes (largest step %.4f)", maxJump);
}

static void testDisabledAndInvert() {
    std::printf("disabled axes, inversion, determinism\n");
    std::string e;
    MotionConfig two = MotionConfig::loadFile(D + "/motion/generic_2dof.json", &e);
    MotionCueing c(two);
    MotionInput in = accel(2.0, 2.0, 1.0); in.angularVelocity[2] = 0.5; in.suspension = 0.01;
    run(c, in, 6);
    auto o = c.output();
    CHECK(o[kSurge] == 0 && o[kSway] == 0 && o[kHeave] == 0 && o[kYaw] == 0, "disabled axes stay at zero");
    CHECK(o[kPitch] > 0 && o[kRoll] > 0, "pitch and roll cue");
    MotionConfig inv = two; inv.invert[kPitch] = true;
    MotionCueing ci(inv);
    run(ci, in, 6);
    CHECK(std::fabs(ci.output()[kPitch] + o[kPitch]) < 1e-12 && std::fabs(ci.output()[kRoll] - o[kRoll]) < 1e-12, "invert flips only that axis");
    MotionCueing c2(two);
    run(c2, in, 6);
    CHECK(c2.output() == o, "deterministic");
}

static void testPackets() {
    std::printf("packets\n");
    CHECK(sizeof(MotionPacketV1) == 116, "packet size");
    CHECK(offsetof(MotionPacketV1, pose) == 16 && offsetof(MotionPacketV1, normalized) == 40 && offsetof(MotionPacketV1, specificForce) == 64 &&
          offsetof(MotionPacketV1, angularVelocity) == 76 && offsetof(MotionPacketV1, vehicleAttitude) == 88 && offsetof(MotionPacketV1, speed) == 100 &&
          offsetof(MotionPacketV1, gain) == 112, "documented offsets");
    MotionConfig cfg = cfg6(); cfg.startRampS = 0.05;
    MotionCueing c(cfg);
    run(c, accel(3.0), 3);
    MotionFrame f; f.input = accel(3.0); f.time = 12.5; f.speed = 10; f.gear = 2; f.status = 4;
    MotionPacketV1 p = motionPacket(c, f, 77);
    CHECK(std::memcmp(p.magic, "IDSM", 4) == 0 && p.sequence == 77 && p.status == 4 && p.gear == 2.0f, "header");
    CHECK(std::fabs(p.pose[kPitch] - float(c.output()[kPitch])) < 1e-6 && std::fabs(p.normalized[kPitch] * cfg.limit[kPitch] - p.pose[kPitch]) < 1e-5, "pose and normalized");
    MotionOutputSpec s; s.format = "text"; s.fields = {"pitch", "pitch_n", "gear", "speed_kph", "sequence"}; s.separator = ";"; s.prefix = "<"; s.suffix = ">"; s.decimals = 2;
    std::string line = motionTextLine(s, c, f, 9);
    char want[128];
    std::snprintf(want, sizeof want, "<%.2f;%.2f;2;36.00;9>", rad2deg(c.output()[kPitch]), c.normalized()[kPitch]);
    CHECK(line == want, "text line %s, want %s", line.c_str(), want);
}

static void testSessionUdp() {
    std::printf("UDP feed from a lesson\n");
    UdpSocket rx;
    int port = 0;
    for (int p = 47231; p < 47260 && !port; ++p) if (rx.bind(p)) port = p;
    CHECK(port > 0, "bind a receive port");
    if (!port) return;
    Session s;
    std::string err;
    CHECK(s.load(D + "/lessons/basic_moveoff_stop.json", D, &err), "load lesson: %s", err.c_str());
    MotionConfig cfg = cfg6();
    cfg.outputs[0].port = port;
    cfg.rateHz = 50;
    CHECK(s.addMotion(cfg, &err), "addMotion: %s", err.c_str());
    MotionConfig bad = cfg; bad.slot = 3;
    std::string e2;
    CHECK(!s.addMotion(bad, &e2) && !e2.empty(), "slot outside the lesson refused");

    auto legs = AutoDriverPlan::fromLessonJson(Json::loadFile(D + "/lessons/basic_moveoff_stop.json")["autodriver"]);
    AutoDriver d; d.setPlan(legs[0]);
    int received = 0, beforeSettle = 0; double maxNeutralDev = 0, peakSurge = 0;
    bool inLimits = true; std::uint32_t lastSeq = 0; bool seqOk = true;
    char buf[256];
    auto drain = [&](int tick) {
        for (int n; (n = rx.receive(buf, sizeof buf)) > 0;) {
            if (n != static_cast<int>(sizeof(MotionPacketV1)) || std::memcmp(buf, "IDSM", 4) != 0) continue;
            MotionPacketV1 p; std::memcpy(&p, buf, sizeof p);
            if (received && p.sequence != lastSeq + 1) seqOk = false;
            lastSeq = p.sequence; ++received;
            for (int k = 0; k < 6; ++k) if (std::fabs(p.normalized[k]) > 1.0f) inLimits = false;
            if (tick < 95) { ++beforeSettle; for (int k = 0; k < 6; ++k) maxNeutralDev = std::max(maxNeutralDev, double(std::fabs(p.pose[k]))); }
            peakSurge = std::max(peakSurge, double(p.pose[kSurge]));
        }
    };
    for (int i = 0; i < 1500; ++i) {
        s.tick(d.update(*s.world.vehicles[0], World::kControlDt));
        s.stepMotion(World::kControlDt);
        drain(i);
    }
    CHECK(received >= 740 && received <= 760, "50 Hz for 15 s (%d packets)", received);
    CHECK(seqOk, "sequence increments by one");
    CHECK(beforeSettle > 0 && maxNeutralDev == 0, "neutral while the vehicle settles after load (%.3g)", maxNeutralDev);
    CHECK(inLimits, "normalized pose within -1..1 for the whole drive");
    CHECK(peakSurge > 0.002, "move-off gives a forward surge cue (%.4f m)", peakSurge);

    s.command("pause");
    for (int i = 0; i < 300; ++i) { s.stepMotion(World::kControlDt); drain(2000); }
    MotionPacketV1 last; std::memcpy(&last, buf, sizeof last);
    CHECK((last.status & 1u) && last.gain == 0.0f, "paused: status bit set and gain at 0 (status %u, gain %.2f)", last.status, last.gain);
    CHECK(s.motionLinks()[0]->cueing().gain() == 0, "faded to neutral while paused");
}

int main() {
    testConfigs();
    testRest();
    testSurge();
    testTurn();
    testLimitsAndSpikes();
    testFade();
    testDisabledAndInvert();
    testPackets();
    testSessionUdp();
    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
