#include "ids/vehicle.h"
#include <algorithm>
#include <array>
#include <cstring>

namespace ids {

// ---------------------------------------------------------------- profile loading

static TyreParams tyreFrom(const Json& j, const TyreParams& d) {
    TyreParams t = d;
    t.radius = j.get("radius", t.radius);
    t.width = j.get("width", t.width);
    t.verticalStiffness = j.get("vertical_stiffness", t.verticalStiffness);
    t.verticalDamping = j.get("vertical_damping", t.verticalDamping);
    t.mu = j.get("mu", t.mu);
    t.loadSensitivity = j.get("load_sensitivity", t.loadSensitivity);
    t.nominalLoad = j.get("nominal_load", t.nominalLoad);
    t.peakSlipRatio = j.get("peak_slip_ratio", t.peakSlipRatio);
    t.peakSlipAngle = deg2rad(j.get("peak_slip_angle_deg", rad2deg(t.peakSlipAngle)));
    t.C = j.get("shape_c", t.C);
    t.E = j.get("shape_e", t.E);
    t.relaxLong = j.get("relax_long", t.relaxLong);
    t.relaxLat = j.get("relax_lat", t.relaxLat);
    t.pneumaticTrail = j.get("pneumatic_trail", t.pneumaticTrail);
    t.dual = j.getBool("dual", t.dual);
    t.pressureKpa = j.get("pressure_kpa", t.pressureKpa);
    return t;
}

VehicleProfile VehicleProfile::fromJson(const Json& j) {
    VehicleProfile p;
    p.raw = j;
    p.id = j.get("id", "vehicle");
    p.name = j["name"].str(p.id);
    p.category = j.get("category", "basic");
    p.validationStatus = j.get("validation_status", "unvalidated");
    p.notes = j.get("notes", "");
    const Json& d = j["dimensions"];
    p.length = d.get("length", p.length); p.width = d.get("width", p.width);
    p.height = d.get("height", p.height); p.frameHeight = d.get("frame_height", p.frameHeight);
    for (auto& s : j["body_sections"].items())
        p.sections.push_back({s.get("x_from", -p.length / 2), s.get("x_to", p.length / 2), s.get("top", p.height)});
    const Json& m = j["mass"];
    p.curbMass = m.get("curb", p.curbMass); p.cgHeight = m.get("cg_height", p.cgHeight); p.cgX = m.get("cg_x", p.cgX);
    p.payloadMax = m.get("payload_max", p.payloadMax);
    p.payloadXFrom = m["payload_region"][0].num(p.payloadXFrom); p.payloadXTo = m["payload_region"][1].num(p.payloadXTo);
    p.cd = j["aero"].get("cd", p.cd); p.frontalArea = j["aero"].get("frontal_area", p.frontalArea);

    TyreParams defTyre = tyreFrom(j["tyre_default"], TyreParams{});
    for (auto& a : j["axles"].items()) {
        AxleSpec ax;
        ax.x = a.get("x", 0.0); ax.track = a.get("track", 1.6);
        ax.steer = a.getBool("steer", false); ax.driven = a.getBool("driven", false);
        ax.rideFrequencyHz = a.get("ride_frequency_hz", ax.rideFrequencyHz);
        ax.dampingRatio = a.get("damping_ratio", ax.dampingRatio);
        ax.bumpTravel = a.get("bump_travel", ax.bumpTravel); ax.droopTravel = a.get("droop_travel", ax.droopTravel);
        ax.unsprungMass = a.get("unsprung_mass", ax.unsprungMass);
        ax.armLength = a.get("arm_length", ax.armLength); ax.springLength = a.get("spring_length", ax.springLength);
        ax.wheelInertia = a.get("wheel_inertia", ax.wheelInertia);
        ax.brakeTorque = a.get("brake_torque", ax.brakeTorque);
        ax.tyre = tyreFrom(a["tyre"], defTyre);
        p.axles.push_back(ax);
    }
    const Json& s = j["steering"];
    p.steering.lockToLockDeg = s.get("lock_to_lock_deg", p.steering.lockToLockDeg);
    p.steering.maxRoadWheelDeg = s.get("max_road_wheel_deg", p.steering.maxRoadWheelDeg);
    p.steering.ackermann = s.get("ackermann", p.steering.ackermann);
    p.steering.assist = s.get("assist", p.steering.assist);
    p.steering.casterTrail = s.get("caster_trail", p.steering.casterTrail);
    p.steering.rateDegPerSec = s.get("rate_deg_per_sec", p.steering.rateDegPerSec);

    const Json& e = j["engine"];
    for (auto& pt : e["torque_curve"].items()) p.engine.torqueCurve.add(pt[0].num(), pt[1].num());
    if (p.engine.torqueCurve.n == 0) { p.engine.torqueCurve.add(0, 0); p.engine.torqueCurve.add(1000, 300); p.engine.torqueCurve.add(4000, 250); }
    p.engine.idleRpm = e.get("idle_rpm", p.engine.idleRpm); p.engine.stallRpm = e.get("stall_rpm", p.engine.stallRpm);
    p.engine.redlineRpm = e.get("redline_rpm", p.engine.redlineRpm); p.engine.limiterRpm = e.get("limiter_rpm", p.engine.redlineRpm + 200);
    p.engine.inertia = e.get("inertia", p.engine.inertia);
    p.engine.frictionTorque = e.get("friction_torque", p.engine.frictionTorque);
    p.engine.frictionPerRpm = e.get("friction_per_rpm", p.engine.frictionPerRpm);
    p.engine.engineBrakeTorque = e.get("engine_brake_torque", p.engine.engineBrakeTorque);
    p.engine.starterTorque = e.get("starter_torque", p.engine.starterTorque);
    p.engine.diesel = e.getBool("diesel", true);

    const Json& g = j["gearbox"];
    p.gearbox.type = g.get("type", "manual") == std::string("automatic") ? TransmissionType::Automatic : TransmissionType::Manual;
    for (auto& r : g["ratios"].items()) p.gearbox.forward.push_back(r.num());
    if (p.gearbox.forward.empty()) p.gearbox.forward = {4.3, 2.5, 1.5, 1.0, 0.8};
    p.gearbox.reverse = g.get("reverse", p.gearbox.reverse);
    p.gearbox.finalDrive = g.get("final_drive", p.gearbox.finalDrive);
    p.gearbox.efficiency = g.get("efficiency", p.gearbox.efficiency);
    p.gearbox.clutchMaxTorque = g.get("clutch_max_torque", p.gearbox.clutchMaxTorque);
    p.gearbox.upshiftRpm = g.get("upshift_rpm", p.gearbox.upshiftRpm);
    p.gearbox.downshiftRpm = g.get("downshift_rpm", p.gearbox.downshiftRpm);
    p.gearbox.converterK = g.get("converter_k", p.gearbox.converterK);
    p.gearbox.converterStallRatio = g.get("converter_stall_ratio", p.gearbox.converterStallRatio);

    const Json& b = j["brakes"];
    p.brakes.handbrakeTorque = b.get("handbrake_torque", p.brakes.handbrakeTorque);
    p.brakes.lagTime = b.get("lag_time", p.brakes.lagTime);
    p.brakes.abs = b.getBool("abs", p.brakes.abs);
    p.brakes.airBrakes = b.getBool("air_brakes", p.brakes.airBrakes);

    const Json& v = j["driver"];
    if (v.has("eye")) p.driverEye = {v["eye"][0].num(), v["eye"][1].num(), v["eye"][2].num()};
    for (auto& mm : v["mirrors"].items()) p.mirrors.push_back({mm[0].num(), mm[1].num(), mm[2].num()});
    p.turningCircleRef = j["reference"].get("kerb_to_kerb_m", j["reference"].get("turning_circle_m", 0.0));
    p.wallToWallRef = j["reference"].get("wall_to_wall_m", 0.0);
    p.brakingRef100to0 = j["reference"].get("stopping_distance_50kph_m", 0.0);
    p.tracks = TrackSpec::fromJson(j["tracks"]);
    p.runFlat = j["tyre_default"].getBool("run_flat", false);
    p.gradientLimitPct = j["limits"].get("gradient_percent", 0.0);
    p.sideSlopeLimitPct = j["limits"].get("side_slope_percent", 0.0);
    return p;
}

VehicleProfile VehicleProfile::loadFile(const std::string& path) { return fromJson(Json::loadFile(path)); }

// ---------------------------------------------------------------- construction

Vehicle::Vehicle(const VehicleProfile& p) : prof_(p) { build(); }

double Vehicle::frontAxleX() const { double m = -1e9; for (auto& a : prof_.axles) m = std::max(m, a.x); return m; }
double Vehicle::rearAxleX() const { double m = 1e9; for (auto& a : prof_.axles) m = std::min(m, a.x); return m; }

void Vehicle::build() {
    body_ = SoftBody{};
    wheels_.clear(); chassis_.clear(); panels_.clear();
    frontGroup_.clear(); rearGroup_.clear(); leftGroup_.clear(); rightGroup_.clear(); payloadNodes_.clear();
    const auto& P = prof_;

    double unsprungTotal = 0;
    for (auto& a : P.axles) unsprungTotal += 2 * a.unsprungMass;
    double sprung = std::max(100.0, P.curbMass - unsprungTotal);

    // ---- stations along the body
    int nSeg = std::max(3, static_cast<int>(std::ceil(P.length / 0.85)));
    std::vector<double> xs;
    for (int i = 0; i <= nSeg; ++i) xs.push_back(-P.length / 2 + P.length * i / nSeg);
    auto topAt = [&](double x) {
        for (auto& s : P.sections) if (x >= s.xFrom - 1e-6 && x <= s.xTo + 1e-6) return s.top;
        return P.height;
    };
    double w2 = P.width / 2;
    double zb = P.frameHeight;

    // Mass weights: linear along x to hit cgX, split bottom/top to hit cgHeight.
    double meanTop = 0; for (double x : xs) meanTop += topAt(x); meanTop /= xs.size();
    double topFrac = clamp((P.cgHeight - zb) / std::max(0.2, meanTop - zb), 0.05, 0.6);
    // weights w(x) = 1 + b x ; mean x weighted = cgX
    double sx = 0, sxx = 0; for (double x : xs) { sx += x; sxx += x * x; }
    double nst = static_cast<double>(xs.size());
    double bcoef = (P.cgX * nst - sx) / std::max(1e-6, sxx - P.cgX * sx);
    double wsum = 0; std::vector<double> wst;
    for (double x : xs) { double w = std::max(0.15, 1 + bcoef * x); wst.push_back(w); wsum += w; }

    const double mountMassEach = 15.0;
    int mountsPerWheel = 3;
    double mountMassTotal = mountMassEach * mountsPerWheel * 2 * P.axles.size();
    double latticeMass = sprung - mountMassTotal;

    std::vector<std::array<int, 4>> st;  // BL BR TL TR per station
    for (std::size_t i = 0; i < xs.size(); ++i) {
        double m = latticeMass * wst[i] / wsum;
        double mb = m * (1 - topFrac) / 2, mt = m * topFrac / 2;
        double zt = topAt(xs[i]);
        std::array<int, 4> s;
        s[0] = body_.addNode({xs[i], w2, zb}, mb);
        s[1] = body_.addNode({xs[i], -w2, zb}, mb);
        s[2] = body_.addNode({xs[i], w2 * 0.92, zt}, mt);
        s[3] = body_.addNode({xs[i], -w2 * 0.92, zt}, mt);
        for (int k : s) { chassis_.push_back(k); body_.nodes[k].radius = 0.08; body_.nodes[k].friction = 0.5; }
        leftGroup_.push_back(s[0]); rightGroup_.push_back(s[1]);
        if (xs[i] >= P.payloadXFrom && xs[i] <= P.payloadXTo) { payloadNodes_.push_back(s[0]); payloadNodes_.push_back(s[1]); }
        st.push_back(s);
    }
    // Lever groups for applying couples: nearest stations to front and rear axles.
    auto nearestStation = [&](double x) { std::size_t b = 0; for (std::size_t i = 0; i < xs.size(); ++i) if (std::fabs(xs[i] - x) < std::fabs(xs[b] - x)) b = i; return b; };
    std::size_t fs = nearestStation(frontAxleX()), rs = nearestStation(rearAxleX());
    if (fs == rs) fs = std::min(xs.size() - 1, rs + 1);
    frontGroup_ = {st[fs][0], st[fs][1]};
    rearGroup_ = {st[rs][0], st[rs][1]};

    // ---- beams: stiffness from the pair's reduced mass and a target frequency, which keeps every
    // beam inside the explicit integrator's stability limit regardless of vehicle size.
    auto tunedBeam = [&](int a, int b, double freqHz, double zeta, BeamType type) {
        double ma = body_.nodes[static_cast<std::size_t>(a)].mass, mb = body_.nodes[static_cast<std::size_t>(b)].mass;
        double mr = ma * mb / (ma + mb);
        double w = 2 * kPi * freqHz;
        double k = mr * w * w;
        return body_.addBeam(a, b, k, 2 * zeta * std::sqrt(k * mr), type);
    };
    auto structBeam = [&](int a, int b, double freqHz, double yield, double brk) {
        int id = tunedBeam(a, b, freqHz, 0.15, BeamType::Structure);
        body_.beams[static_cast<std::size_t>(id)].yieldStrain = yield; body_.beams[static_cast<std::size_t>(id)].breakStrain = brk;
    };
    const double fFrame = 70, fBody = 55;
    for (std::size_t i = 0; i < st.size(); ++i) {
        auto& s = st[i];
        structBeam(s[0], s[1], fFrame, 0.05, 0.3);   // bottom cross
        structBeam(s[2], s[3], fBody, 0.03, 0.25);   // roof cross
        structBeam(s[0], s[2], fBody, 0.03, 0.25);   // left pillar
        structBeam(s[1], s[3], fBody, 0.03, 0.25);   // right pillar
        structBeam(s[0], s[3], fBody, 0.03, 0.25);   // station diagonals
        structBeam(s[1], s[2], fBody, 0.03, 0.25);
        if (i + 1 < st.size()) {
            auto& t = st[i + 1];
            for (int k = 0; k < 4; ++k) structBeam(s[k], t[k], k < 2 ? fFrame : fBody, k < 2 ? 0.05 : 0.03, 0.3);
            structBeam(s[0], t[1], fFrame, 0.05, 0.3); structBeam(s[1], t[0], fFrame, 0.05, 0.3);  // floor diagonals
            structBeam(s[2], t[3], fBody, 0.03, 0.25); structBeam(s[3], t[2], fBody, 0.03, 0.25);  // roof diagonals
            structBeam(s[0], t[2], fBody, 0.03, 0.25); structBeam(s[2], t[0], fBody, 0.03, 0.25);  // left side
            structBeam(s[1], t[3], fBody, 0.03, 0.25); structBeam(s[3], t[1], fBody, 0.03, 0.25);  // right side
            // Panels for rendering (outer faces): left, right, roof, floor
            panels_.push_back({s[0], t[0], t[2], s[2]});
            panels_.push_back({t[1], s[1], s[3], t[3]});
            panels_.push_back({s[2], t[2], t[3], s[3]});
            panels_.push_back({s[1], t[1], t[0], s[0]});
        }
    }
    panels_.push_back({st.back()[0], st.back()[1], st.back()[3], st.back()[2]});  // front face
    panels_.push_back({st.front()[1], st.front()[0], st.front()[2], st.front()[3]});  // rear face

    // ---- static axle loads (sprung) from CG position
    std::vector<double> axleLoad(P.axles.size(), 0.0);
    {
        // Group axles in front of / behind CG and use lever rule on the group centroids.
        double xf = 0, xr = 0; int nf = 0, nr = 0;
        for (auto& a : P.axles) { if (a.x >= P.cgX) { xf += a.x; ++nf; } else { xr += a.x; ++nr; } }
        if (nf && nr) {
            xf /= nf; xr /= nr;
            double frontShare = (P.cgX - xr) / (xf - xr);
            for (std::size_t i = 0; i < P.axles.size(); ++i)
                axleLoad[i] = sprung * (P.axles[i].x >= P.cgX ? frontShare / nf : (1 - frontShare) / nr);
        } else for (auto& l : axleLoad) l = sprung / P.axles.size();
    }

    // Payload share per axle (lever rule on the payload centroid); springs are rated at ~60 % of
    // maximum payload so laden and unladen ride both stay within the bump-stop travel.
    std::vector<double> payloadShare(P.axles.size(), 0.0);
    {
        double xp = 0.5 * (P.payloadXFrom + P.payloadXTo);
        double xf = -1e9, xr = 1e9;
        for (auto& a : P.axles) { xf = std::max(xf, a.x); xr = std::min(xr, a.x); }
        double fShare = xf > xr ? clamp((xp - xr) / (xf - xr), 0.0, 1.0) : 0.5;
        int nf = 0, nr = 0;
        for (auto& a : P.axles) { if (a.x > 0.5 * (xf + xr)) ++nf; else ++nr; }
        for (std::size_t i = 0; i < P.axles.size(); ++i)
            payloadShare[i] = P.payloadMax * (P.axles[i].x > 0.5 * (xf + xr) ? fShare / std::max(1, nf) : (1 - fShare) / std::max(1, nr));
    }

    // ---- suspension + wheels
    auto connectNearest = [&](int node, int count, double freqHz) {
        std::vector<std::pair<double, int>> d;
        for (int c : chassis_) d.push_back({(body_.nodes[c].pos - body_.nodes[node].pos).length2(), c});
        std::sort(d.begin(), d.end());
        for (int i = 0; i < count && i < static_cast<int>(d.size()); ++i)
            tunedBeam(node, d[static_cast<std::size_t>(i)].second, freqHz, 0.2, BeamType::Mount);
    };
    for (std::size_t ai = 0; ai < P.axles.size(); ++ai) {
        const AxleSpec& A = P.axles[ai];
        double R = A.tyre.radius;
        double cornerSprung = axleLoad[ai] / 2;
        for (int side = 0; side < 2; ++side) {
            double sy = side == 0 ? 1.0 : -1.0;
            Wheel w;
            w.axle = static_cast<int>(ai); w.side = sy;
            w.inertia = A.wheelInertia * (A.tyre.dual ? 2 : 1);
            w.brakeMax = A.brakeTorque; w.driven = A.driven; w.steer = A.steer; w.tyre = A.tyre;
            double yh = sy * A.track / 2;
            std::string tagSuffix = std::to_string(ai) + (side == 0 ? "L" : "R");
            w.hub = body_.addNode({A.x, yh, R}, A.unsprungMass, "hub_" + tagSuffix);
            body_.nodes[w.hub].groundCollision = false;  // the tyre model handles hub-ground contact
            double yp = sy * (A.track / 2 - A.armLength);
            w.pivotA = body_.addNode({A.x + 0.35, yp, R}, mountMassEach, "pivotF_" + tagSuffix);
            w.pivotB = body_.addNode({A.x - 0.35, yp, R}, mountMassEach, "pivotR_" + tagSuffix);
            int top = body_.addNode({A.x, yh, R + A.springLength}, mountMassEach, "springtop_" + tagSuffix);
            for (int n : {w.pivotA, w.pivotB, top}) { body_.nodes[n].groundCollision = false; connectNearest(n, 6, 90); }
            // Swing arm: stiff links hub->pivots (one degree of freedom: vertical arc).
            for (int pv : {w.pivotA, w.pivotB}) tunedBeam(w.hub, pv, 90, 0.25, BeamType::Mount);
            // Spring/damper with preload so the static ride height equals the build geometry.
            double ratedMass = cornerSprung + 0.6 * payloadShare[ai] / 2;
            double kw = ratedMass * std::pow(2 * kPi * A.rideFrequencyHz, 2);
            double cw = 2 * A.dampingRatio * std::sqrt(kw * ratedMass);
            w.springBeam = body_.addBeam(w.hub, top, kw, cw, BeamType::Suspension);
            Beam& sb = body_.beams[static_cast<std::size_t>(w.springBeam)];
            double L0 = sb.restLength;
            sb.restLength = L0 + cornerSprung * kGravity / kw;  // preloaded (compressed) spring carries the static corner load
            sb.originalRest = L0;  // store the design length for compression readout
            sb.minLength = L0 - A.bumpTravel; sb.maxLength = L0 + A.droopTravel; sb.stopStiffness = kw * 25;
            // Tyre vertical stiffness defaults scale with load if not specified sensibly.
            if (w.tyre.nominalLoad <= 0) w.tyre.nominalLoad = (cornerSprung + A.unsprungMass) * kGravity;
            wheels_.push_back(w);
        }
    }
    // Tracked vehicles: the track runs up from the first/last road wheel to the idler and sprocket,
    // so ground met by the hull ends (steep slopes, banks) is climbed on the track, not dug into.
    if (P.tracks.enabled) {
        for (int c : chassis_) {
            Node& nd = body_.nodes[static_cast<std::size_t>(c)];
            if (nd.pos.x > frontAxleX() + 0.1 || nd.pos.x < rearAxleX() - 0.1) nd.friction = 0.05;
        }
    }
    baseMass_.clear(); for (auto& n : body_.nodes) baseMass_.push_back(n.mass);
    buildOrigin_ = {};
    pt_.configure(P.engine, P.gearbox, P.brakes);
    updateFrame();
}

void Vehicle::spawn(const Terrain& t, double x, double y, double heading) {
    build();
    double ground = t.height(x, y);
    body_.transform(Mat3::rotZ(heading), {0, 0, 0}, {x, y, ground + 0.01});
    body_.zeroVelocities();
    // Settle: run physics with brakes on for a short time so the suspension finds equilibrium.
    DriverInputs hold; hold.brake = 1; hold.handbrake = 1;
    for (int i = 0; i < 1600; ++i) {
        if (i % 20 == 0) controlUpdate(0.01, hold, 0);
        physicsStep(0.0005, t);
    }
    for (auto& w : wheels_) { w.omega = 0; w.ts = TyreState{}; w.shearX = w.shearY = 0; }
    track_ = TrackState{};
    body_.zeroVelocities();
    pt_.reset();
    havePrev_ = false;
    steerWheelDeg_ = 0;
}

void Vehicle::setPayload(double kg) {
    payload_ = clamp(kg, 0.0, prof_.payloadMax * 1.5);
    for (std::size_t i = 0; i < body_.nodes.size(); ++i) body_.setNodeMass(static_cast<int>(i), baseMass_[i]);
    if (payloadNodes_.empty()) return;
    double each = payload_ / payloadNodes_.size();
    for (int n : payloadNodes_) body_.setNodeMass(n, baseMass_[static_cast<std::size_t>(n)] + each);
}

void Vehicle::puncture(int i) {
    if (i < 0 || i >= static_cast<int>(wheels_.size())) return;
    Wheel& w = wheels_[static_cast<std::size_t>(i)];
    if (w.punctured) return;
    w.punctured = true;
    if (prof_.tracks.enabled) return;   // road wheels have solid tyres
    if (prof_.runFlat) {   // run-flat insert: the tyre keeps most of its shape and grip
        w.tyre.verticalStiffness *= 0.7; w.tyre.mu *= 0.9; w.tyre.radius *= 0.97; w.tyre.peakSlipAngle *= 1.3;
        return;
    }
    w.tyre.verticalStiffness *= 0.25; w.tyre.mu *= 0.6; w.tyre.radius *= 0.9; w.tyre.peakSlipAngle *= 1.8;
}

void Vehicle::repair() {
    Faults f; faults_ = f;
    for (auto& w : wheels_) { if (w.punctured) { w.tyre = prof_.axles[static_cast<std::size_t>(w.axle)].tyre; w.punctured = false; } }
}

// ---------------------------------------------------------------- frame / helpers

static Vec3 groupAvg(const SoftBody& b, const std::vector<int>& g) {
    Vec3 p; for (int i : g) p += b.nodes[static_cast<std::size_t>(i)].pos; return g.empty() ? p : p / static_cast<double>(g.size());
}

void Vehicle::updateFrame() {
    Vec3 f = groupAvg(body_, frontGroup_), r = groupAvg(body_, rearGroup_);
    Vec3 l = groupAvg(body_, leftGroup_), rr = groupAvg(body_, rightGroup_);
    Vec3 x = (f - r).normalized();
    Vec3 y0 = (l - rr);
    Vec3 z = x.cross(y0).normalized();
    Vec3 y = z.cross(x);
    frame_.c0 = x; frame_.c1 = y; frame_.c2 = z;
    // Origin: midpoint of left/right lattice bottoms projected down to ground level of the build.
    Vec3 mid = (l + rr) * 0.5;
    pos_ = mid - z * prof_.frameHeight;
}

void Vehicle::applyRemoteState(const std::vector<Vec3>& nodePositions, const std::vector<std::array<double, 3>>& wheels,
                               const VehicleTelemetry& tel, const DriverInputs& in) {
    for (std::size_t i = 0; i < nodePositions.size() && i < body_.nodes.size(); ++i) {
        body_.nodes[i].vel = (nodePositions[i] - body_.nodes[i].pos) * 100.0;
        body_.nodes[i].pos = nodePositions[i];
    }
    for (std::size_t i = 0; i < wheels.size() && i < wheels_.size(); ++i) {
        wheels_[i].steerAngle = wheels[i][0]; wheels_[i].spinAngle = wheels[i][1]; wheels_[i].compression = wheels[i][2];
    }
    tel_ = tel;
    in_ = in;
    updateFrame();
}

Vec3 Vehicle::bodyToWorld(const Vec3& b) const {
    // body coords: x from centre, y left, z from ground. Lattice mid is at x = mean of stations (0).
    return pos_ + frame_ * b;
}

void Vehicle::applyCouple(const Vec3& M) {
    // Express the couple with force pairs on lever node groups (pitch via front/rear, roll via left/right).
    Vec3 Mb = frame_.transposeMul(M);
    {
        Vec3 d = groupAvg(body_, frontGroup_) - groupAvg(body_, rearGroup_);
        Vec3 Mp = frame_.c1 * Mb.y;  // pitch component
        double d2 = d.length2();
        if (d2 > 1e-6) {
            Vec3 f = Mp.cross(d) / d2;   // d x f = Mp  ->  f = (Mp x d)/|d|^2 (Mp perpendicular to d)
            for (int i : frontGroup_) body_.nodes[static_cast<std::size_t>(i)].force += f / static_cast<double>(frontGroup_.size());
            for (int i : rearGroup_) body_.nodes[static_cast<std::size_t>(i)].force -= f / static_cast<double>(rearGroup_.size());
        }
    }
    {
        Vec3 d = groupAvg(body_, leftGroup_) - groupAvg(body_, rightGroup_);
        Vec3 Mr = frame_.c0 * Mb.x;  // roll component
        double d2 = d.length2();
        if (d2 > 1e-6) {
            Vec3 f = Mr.cross(d) / d2;
            for (int i : leftGroup_) body_.nodes[static_cast<std::size_t>(i)].force += f / static_cast<double>(leftGroup_.size());
            for (int i : rightGroup_) body_.nodes[static_cast<std::size_t>(i)].force -= f / static_cast<double>(rightGroup_.size());
        }
    }
}

// ---------------------------------------------------------------- control (100 Hz)

void Vehicle::controlUpdate(double dt, const DriverInputs& in, double time) {
    in_ = in;
    const auto& S = prof_.steering;
    // Steering: absolute wheel angle clamped to the vehicle's lock, rate-limited by the rack/assist.
    double lock = S.lockToLockDeg / 2;
    double target = clamp(in.steeringWheelDeg, -lock, lock);
    double rate = S.rateDegPerSec * (faults_.steeringAssistLoss ? 0.5 : 1.0) * dt;
    steerWheelDeg_ += clamp(target - steerWheelDeg_, -rate, rate);
    double ratio = lock / S.maxRoadWheelDeg;
    double delta = deg2rad(steerWheelDeg_ / ratio);  // mean road-wheel angle

    // Ackermann geometry per steered wheel.
    double wb = std::max(0.5, frontAxleX() - rearAxleX());
    for (auto& w : wheels_) {
        if (!w.steer) { w.steerAngle = 0; continue; }
        const AxleSpec& A = prof_.axles[static_cast<std::size_t>(w.axle)];
        double axleWb = std::max(0.5, A.x - rearAxleX());
        double d = delta * axleWb / wb;  // secondary steer axles turn less
        if (std::fabs(d) < 1e-5) { w.steerAngle = d; continue; }
        double Rt = axleWb / std::tan(std::fabs(d));
        bool inner = (d > 0) == (w.side > 0);
        double ack = std::atan(axleWb / (Rt + (inner ? -1 : 1) * A.track / 2));
        w.steerAngle = sign(d) * lerp(std::fabs(d), ack, S.ackermann);
    }

    if (prof_.tracks.enabled) controlUpdateTracked(dt, delta);
    if (faults_.engineStall) { pt_.forceStall(); faults_.engineStall = false; }

    // Vehicle speed along heading.
    Vec3 v = body_.averageVelocity();
    double fwd = v.dot(frame_.c0);

    pt_.controlUpdate(dt, in.throttle, in.clutch, in.brake, in.gear, in.shiftUp, in.shiftDown, in.autoSelector,
                      in.ignition, in.starter, fwd, faults_.brakeFade);

    // ABS (per wheel, simple threshold control).
    bool absOn = prof_.brakes.abs && !faults_.absFailure;
    for (auto& w : wheels_) {
        if (!absOn || std::fabs(fwd) < 2.0) { w.absRelease = false; continue; }
        double pk = w.tyre.peakSlipRatio;
        if (!w.absRelease && w.ts.kappa < -1.25 * pk) w.absRelease = true;
        else if (w.absRelease && w.ts.kappa > -0.75 * pk) w.absRelease = false;
    }

    // Telemetry (body-frame accelerations for motion platforms, angular rates).
    tel_.time = time;
    tel_.position = pos_;
    tel_.velocity = v;
    tel_.speed = v.length();
    tel_.speedKph = tel_.speed * 3.6;
    tel_.forwardSpeed = fwd;
    if (havePrev_) {
        Vec3 aw = (v - prevVel_) / dt;
        Vec3 ab = frame_.transposeMul(aw + Vec3{0, 0, kGravity});  // specific force incl. gravity
        tel_.accelBody = tel_.accelBody * 0.7 + ab * 0.3;
        // angular velocity from frame change: w ~ (sum over axes of prev x new)/2 / dt
        Vec3 wv = (prevFrame_.c0.cross(frame_.c0) + prevFrame_.c1.cross(frame_.c1) + prevFrame_.c2.cross(frame_.c2)) * (0.5 / dt);
        tel_.angVelBody = tel_.angVelBody * 0.7 + frame_.transposeMul(wv) * 0.3;
    }
    prevVel_ = v; prevFrame_ = frame_; havePrev_ = true;
    tel_.yaw = std::atan2(frame_.c0.y, frame_.c0.x);
    tel_.pitch = std::asin(clamp(frame_.c0.z, -1.0, 1.0));
    tel_.roll = std::atan2(frame_.c1.z, frame_.c2.z);
    tel_.steeringWheelDeg = steerWheelDeg_;
    tel_.roadWheelDeg = rad2deg(delta);

    // Force feedback: kingpin moment from aligning torque + mechanical trail, through the steering
    // ratio, reduced by power assist; plus dry-park scrub and soft-lock.
    double kingpin = 0, frontLoad = 0;
    for (auto& w : wheels_) if (w.steer) { kingpin += w.ts.mz - w.ts.fy * S.casterTrail; frontLoad += w.ts.fz; }
    double assist = faults_.steeringAssistLoss ? 0.0 : S.assist;
    double swTorque = -kingpin / ratio * (1.0 - 0.85 * assist);  // + = pushes wheel to the left
    double park = clamp(1.0 - tel_.speed / 4.0, 0.0, 1.0) * frontLoad * 0.0009 * (1.0 - 0.85 * assist);
    double steerRate = (target - steerWheelDeg_);
    swTorque -= park * std::tanh(steerRate * 0.2);
    if (std::fabs(in.steeringWheelDeg) > lock) swTorque -= sign(in.steeringWheelDeg) * 25.0 * std::min(1.0, (std::fabs(in.steeringWheelDeg) - lock) / 10.0);
    ffbSmoothed_ = ffbSmoothed_ * 0.6 + swTorque * 0.4;
    tel_.ffbTorqueNm = ffbSmoothed_;
}

// ---------------------------------------------------------------- physics (2 kHz)

void Vehicle::physicsStep(double dt, const Terrain& t) {
    if (prof_.tracks.enabled) { physicsStepTracked(dt, t); return; }
    updateFrame();
    body_.clearForces();
    body_.accumulateGravity();
    body_.accumulateBeamForces();
    body_.collideTerrain(t, dt);

    // Aerodynamic drag on the body nodes.
    Vec3 v = body_.averageVelocity();
    double sp = v.length();
    if (sp > 0.5) {
        Vec3 drag = v * (-0.5 * 1.2 * prof_.cd * prof_.frontalArea * sp);
        double m = 0; for (int c : chassis_) m += body_.nodes[static_cast<std::size_t>(c)].mass;
        for (int c : chassis_) body_.nodes[static_cast<std::size_t>(c)].force += drag * (body_.nodes[static_cast<std::size_t>(c)].mass / m);
    }

    // Tyres.
    double drivenOmega = 0, drivenLoad = 0, drivenInertia = 0; int nDriven = 0;
    const auto& ps = pt_.state();
    for (auto& w : wheels_) {
        Node& hub = body_.nodes[static_cast<std::size_t>(w.hub)];
        double R = w.tyre.radius;
        Vec3 n = t.normal(hub.pos.x, hub.pos.y);
        double gh = t.height(hub.pos.x, hub.pos.y);
        double dist = (hub.pos.z - gh) * n.z;
        double pen = R - dist;
        Vec3 fw = frame_ * Vec3{std::cos(w.steerAngle), std::sin(w.steerAngle), 0};
        Vec3 f = (fw - n * fw.dot(n)).normalized();
        Vec3 l = n.cross(f);
        double vx = hub.vel.dot(f), vy = hub.vel.dot(l);
        double fz = 0;
        if (pen > 0) {
            double vn = hub.vel.dot(n);
            fz = std::max(0.0, w.tyre.verticalStiffness * (w.tyre.dual ? 2 : 1) * pen - w.tyre.verticalDamping * vn);
        }
        double effR = R - std::max(0.0, pen) * 0.3;
        w.surface = t.surface(hub.pos.x, hub.pos.y);
        double surfMu = t.friction(hub.pos.x, hub.pos.y);
        if (double film = t.waterFilm(hub.pos.x, hub.pos.y); film > 0) surfMu *= aquaplaneGrip(w.tyre, std::fabs(vx), film);
        tyreUpdate(w.tyre, w.ts, vx, vy, w.omega * effR, fz, surfMu, dt);
        double roll = -t.rolling(hub.pos.x, hub.pos.y) * fz * std::tanh(vx / 0.3);
        Vec3 ft = f * (w.ts.fx + roll) + l * w.ts.fy;
        hub.force += ft + n * fz;
        w.contactPoint = hub.pos - n * dist;
        // Move the tangential force from hub height to the contact patch (correct load transfer).
        if (fz > 0) applyCouple((n * (-dist)).cross(ft));
        double tyreTorque = -w.ts.fx * effR;
        if (w.driven) { drivenOmega += w.omega; drivenLoad += tyreTorque; drivenInertia += w.inertia; ++nDriven; }
        // Suspension compression readout.
        const Beam& sb = body_.beams[static_cast<std::size_t>(w.springBeam)];
        Vec3 d = body_.nodes[static_cast<std::size_t>(sb.b)].pos - hub.pos;
        w.compression = sb.originalRest - d.length();
    }
    double driveTotal = 0;
    if (nDriven > 0) driveTotal = pt_.physicsStep(dt, drivenOmega / nDriven, drivenLoad, drivenInertia);
    else pt_.physicsStep(dt, 0, 0, 0);

    // Wheel spin integration with brake stiction.
    bool parkLock = prof_.gearbox.type == TransmissionType::Automatic && ps.autoMode == 'P';
    double hbIn = std::max(in_.handbrake, ps.springBrakesApplied ? 1.0 : 0.0);
    double rearX = rearAxleX();
    for (auto& w : wheels_) {
        double effR = w.tyre.radius;
        double tTyre = -w.ts.fx * effR;
        w.driveTorque = w.driven && nDriven ? driveTotal / nDriven : 0;
        double pressure = ps.brakePressure * (w.absRelease ? 0.55 : 1.0);
        double tb = pressure * w.brakeMax;
        if (std::fabs(prof_.axles[static_cast<std::size_t>(w.axle)].x - rearX) < 0.8) tb += hbIn * prof_.brakes.handbrakeTorque;
        if (parkLock && w.driven) tb += 20000;
        w.brakeTorque = tb;
        double tNet = w.driveTorque + tTyre;
        if (std::fabs(w.omega) < 0.5 && std::fabs(tNet) <= tb) {
            w.omega = 0;
        } else {
            double dir = std::fabs(w.omega) > 1e-6 ? sign(w.omega) : sign(tNet);
            double newOmega = w.omega + (tNet - dir * tb) / w.inertia * dt;
            if (w.omega != 0 && sign(newOmega) != sign(w.omega) && tb > 0) newOmega = 0;
            w.omega = newOmega;
        }
        w.spinAngle = std::fmod(w.spinAngle + w.omega * dt, 2 * kPi);
    }

    body_.integrate(dt);
}

double Vehicle::loadTransferRatio() const {
    double l = 0, r = 0;
    for (auto& w : wheels_) (w.side > 0 ? l : r) += std::max(0.0, w.ts.fz);
    return l + r > 1 ? std::fabs(l - r) / (l + r) : 0.0;
}

std::uint64_t Vehicle::stateHash() const {
    // FNV-1a over node positions/velocities and wheel speeds: used to verify deterministic replay.
    std::uint64_t h = 1469598103934665603ULL;
    auto mix = [&](double d) { std::uint64_t u; std::memcpy(&u, &d, 8); for (int i = 0; i < 8; ++i) { h ^= (u >> (i * 8)) & 0xFF; h *= 1099511628211ULL; } };
    for (auto& n : body_.nodes) { mix(n.pos.x); mix(n.pos.y); mix(n.pos.z); mix(n.vel.x); mix(n.vel.y); mix(n.vel.z); }
    for (auto& w : wheels_) mix(w.omega);
    if (prof_.tracks.enabled) { mix(track_.omega[0]); mix(track_.omega[1]); }
    mix(pt_.state().engineOmega);
    return h;
}

}  // namespace ids
