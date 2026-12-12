#include "ids/vehicle.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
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
        ax.selectable = a.getBool("selectable", false);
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
    const Json& cp = j["coupling"];
    if (cp.has("fifth_wheel")) {
        const Json& f = cp["fifth_wheel"];
        p.coupling.fifthWheel = true;
        p.coupling.fifthWheelX = f.get("x", 0.0); p.coupling.fifthWheelHeight = f.get("height", 1.2);
        p.coupling.fifthWheelMass = f.get("mass", 150.0);
    }
    if (cp.has("kingpin")) {
        const Json& k = cp["kingpin"];
        p.coupling.kingpin = true;
        p.coupling.kingpinX = k.get("x", p.length / 2 - 1.0); p.coupling.kingpinHeight = k.get("height", 1.2);
        p.coupling.kingpinMass = k.get("mass", 150.0);
        const Json& l = cp["landing_gear"];
        p.coupling.legsX = l.get("x", p.coupling.kingpinX - 2.3); p.coupling.legsTrack = l.get("track", 1.9);
        p.coupling.legsMass = l.get("mass", 60.0); p.coupling.legsRaise = l.get("raise", 0.3);
        p.coupling.legsTime = l.get("wind_time_s", 3.0);
    }
    p.coupling.maxArticulationDeg = cp.get("max_articulation_deg", p.coupling.maxArticulationDeg);
    p.coupling.jackknifeDeg = cp.get("jackknife_deg", p.coupling.jackknifeDeg);
    p.coupling.captureLateral = cp.get("capture_lateral_m", p.coupling.captureLateral);
    p.coupling.highHitchTol = cp.get("high_hitch_m", p.coupling.highHitchTol);
    p.coupling.lowHitchTol = cp.get("low_hitch_m", p.coupling.lowHitchTol);
    p.tracks = TrackSpec::fromJson(j["tracks"]);
    p.runFlat = j["tyre_default"].getBool("run_flat", false);
    p.gradientLimitPct = j["limits"].get("gradient_percent", 0.0);
    p.sideSlopeLimitPct = j["limits"].get("side_slope_percent", 0.0);
    {
        // class defaults (PLACEHOLDERS) unless the profile gives "fording": {"depth_m", "intake_height_m", "displacement_factor", "status"}
        bool armoured = p.category == "protected" || p.category == "tracked";
        bool heavy = p.category == "intermediate" || p.category == "heavy_articulated";
        double defDepth = p.category == "tracked" ? 1.0 : armoured ? 0.8 : heavy ? 0.6 : 0.5;
        const Json& f = j["fording"];
        p.fordingDepth = f.get("depth_m", defDepth);
        p.intakeHeight = f.get("intake_height_m", p.fordingDepth * 1.3);
        p.displacementFactor = f.get("displacement_factor", armoured ? 0.6 : 0.3);
        p.fordingStatus = f.get("status", f.has("depth_m") ? "PROVISIONAL" : "PLACEHOLDER (class default)");
    }
    {
        // "fuel": {"tank_l", "status"}; without it a PLACEHOLDER tank of about 4 % of the kerb mass
        // in litres (80 L for a 2 t pick-up), 40 to 600 L.
        const Json& f = j["fuel"];
        p.fuelTankL = f.get("tank_l", clamp(std::round(p.curbMass * 0.04 / 5) * 5, 40.0, 600.0));
        p.fuelStatus = f.get("status", f.has("tank_l") ? "PROVISIONAL" : "PLACEHOLDER (estimated from kerb mass)");
    }
    {
        // "transfer_case": {"type": "part_time"|"full_time", "low_ratio", "high_shift_max_kph",
        // "rear_diff_lock", "diff_lock_low_only", "diff_lock_max_kph", "start", "status"} (docs/FOURWD.md)
        const Json& x = j["transfer_case"];
        if (x.isObject()) {
            TransferSpec& T = p.transfer;
            T.present = true;
            T.fullTime = x.get("type", "part_time") == std::string("full_time");
            T.lowRatio = clamp(x.get("low_ratio", T.lowRatio), 1.0, 5.0);
            T.highShiftMaxKph = x.get("high_shift_max_kph", T.highShiftMaxKph);
            T.rangeShiftMaxKph = x.get("range_shift_max_kph", T.rangeShiftMaxKph);
            T.rearDiffLock = x.getBool("rear_diff_lock", false);
            T.diffLockLowOnly = x.getBool("diff_lock_low_only", !T.fullTime);
            T.diffLockMaxKph = x.get("diff_lock_max_kph", T.diffLockMaxKph);
            T.status = x.get("status", "PROVISIONAL");
            int m = T.modeFromName(x.get("start", T.fullTime ? "H4" : "2H"));
            T.startMode = m < 0 ? 0 : m;
        }
    }
    return p;
}

const char* TransferSpec::modeName(int m) const {
    static const char* pt[3] = {"2H", "4H", "4L"};
    static const char* ft[3] = {"H4", "H4L", "L4L"};
    m = std::max(0, std::min(2, m));
    return fullTime ? ft[m] : pt[m];
}

int TransferSpec::modeFromName(const std::string& n) const {
    std::string u; for (char c : n) u += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    for (int m = 0; m < 3; ++m) if (u == modeName(m)) return m;
    // the other family's names are accepted too (lessons written for either kind of selector)
    static const char* pt[3] = {"2H", "4H", "4L"};
    static const char* ft[3] = {"H4", "H4L", "L4L"};
    for (int m = 0; m < 3; ++m) if (u == pt[m] || u == ft[m]) return m;
    return -1;
}

VehicleProfile VehicleProfile::loadFile(const std::string& path) { return fromJson(Json::loadFile(path)); }

// ---------------------------------------------------------------- construction

Vehicle::Vehicle(const VehicleProfile& p) : prof_(p) { build(); fuelL_ = prof_.fuelTankL; }

double Vehicle::frontAxleX() const { double m = -1e9; for (auto& a : prof_.axles) m = std::max(m, a.x); return m; }
double Vehicle::rearAxleX() const { double m = 1e9; for (auto& a : prof_.axles) m = std::min(m, a.x); return m; }
double Vehicle::axleGroupX() const {
    double s = 0; int n = 0;
    for (auto& a : prof_.axles) if (!a.steer) { s += a.x; ++n; }
    return n ? s / n : rearAxleX();
}

void Vehicle::build() {
    body_ = SoftBody{};
    wheels_.clear(); chassis_.clear(); panels_.clear();
    fifthNode_ = kingpinNode_ = -1; legNodes_.clear();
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
        if (xs[i] >= P.payloadXFrom && xs[i] <= P.payloadXTo) {
            payloadNodes_.push_back(s[0]); payloadNodes_.push_back(s[1]);
            if (P.towed()) { payloadNodes_.push_back(s[2]); payloadNodes_.push_back(s[3]); }   // deck load sits on the frame top
        }
        st.push_back(s);
    }
    // Lever groups for applying couples: nearest stations to front and rear axles.
    auto nearestStation = [&](double x) { std::size_t b = 0; for (std::size_t i = 0; i < xs.size(); ++i) if (std::fabs(xs[i] - x) < std::fabs(xs[b] - x)) b = i; return b; };
    // A semi-trailer has no front axle: its frame runs from the kingpin to the rear axle.
    std::size_t fs = nearestStation(P.towed() ? P.coupling.kingpinX : frontAxleX()), rs = nearestStation(rearAxleX());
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
    const double yScale = P.towed() ? 2.0 : 1.0;   // trailer frames are rated for their deck load
    auto structBeam = [&](int a, int b, double freqHz, double yield, double brk) {
        int id = tunedBeam(a, b, freqHz, 0.15, BeamType::Structure);
        body_.beams[static_cast<std::size_t>(id)].yieldStrain = yield * yScale; body_.beams[static_cast<std::size_t>(id)].breakStrain = brk * yScale;
    };
    const double fFrame = 70, fBody = 55;
    // A semi-trailer's payload can be several times its tare: tune its lattice for a part-laden
    // deck so the 12 m frame does not sag like a rope under a full load (stays within the
    // integrator's stability limit when empty).
    std::vector<double> buildMass;
    if (P.towed() && !payloadNodes_.empty()) {
        for (auto& n : body_.nodes) buildMass.push_back(n.mass);
        double each = 0.35 * P.payloadMax / payloadNodes_.size();
        for (int n : payloadNodes_) body_.nodes[static_cast<std::size_t>(n)].mass += each;
    }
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
    for (std::size_t i = 0; i < buildMass.size(); ++i) body_.setNodeMass(static_cast<int>(i), buildMass[i]);
    panels_.push_back({st.back()[0], st.back()[1], st.back()[3], st.back()[2]});  // front face
    panels_.push_back({st.front()[1], st.front()[0], st.front()[2], st.front()[3]});  // rear face

    // ---- static axle loads (sprung) from CG position
    std::vector<double> axleLoad(P.axles.size(), 0.0);
    {
        // Group axles in front of / behind CG and use lever rule on the group centroids.
        double xf = 0, xr = 0; int nf = 0, nr = 0;
        for (auto& a : P.axles) { if (a.x >= P.cgX) { xf += a.x; ++nf; } else { xr += a.x; ++nr; } }
        if (P.towed()) {
            // semi-trailer: the kingpin carries the front share, the axle group the rest
            double xg = 0; for (auto& a : P.axles) xg += a.x; xg /= std::max<std::size_t>(1, P.axles.size());
            double kx = P.coupling.kingpinX;
            double axleShare = kx > xg ? clamp((kx - P.cgX) / (kx - xg), 0.2, 1.0) : 1.0;
            for (auto& l : axleLoad) l = sprung * axleShare / P.axles.size();
        } else if (nf && nr) {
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
        if (P.towed()) {
            double kx = P.coupling.kingpinX;
            double share = kx > xr ? clamp((kx - xp) / (kx - 0.5 * (xf + xr)), 0.2, 1.0) : 1.0;
            for (std::size_t i = 0; i < P.axles.size(); ++i) payloadShare[i] = P.payloadMax * share / P.axles.size();
            xf = xr = 0;   // skip the two-group split below
        }
        int nf = 0, nr = 0;
        for (auto& a : P.axles) { if (a.x > 0.5 * (xf + xr)) ++nf; else ++nr; }
        if (!P.towed())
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
    // ---- coupling hardware: fifth wheel (tractor), kingpin and landing legs (semi-trailer)
    const auto& C = P.coupling;
    if (C.fifthWheel) {
        fifthNode_ = body_.addNode({C.fifthWheelX, 0, C.fifthWheelHeight}, C.fifthWheelMass, "fifth_wheel");
        body_.nodes[static_cast<std::size_t>(fifthNode_)].groundCollision = false;
        connectNearest(fifthNode_, 8, 90);
    }
    if (C.kingpin) {
        kingpinNode_ = body_.addNode({C.kingpinX, 0, C.kingpinHeight}, C.kingpinMass, "kingpin");
        body_.nodes[static_cast<std::size_t>(kingpinNode_)].groundCollision = false;
        connectNearest(kingpinNode_, 8, 90);
        for (double sy : {1.0, -1.0}) {
            int n = body_.addNode({C.legsX, sy * C.legsTrack / 2, zb}, C.legsMass, sy > 0 ? "leg_L" : "leg_R");
            body_.nodes[static_cast<std::size_t>(n)].groundCollision = false;
            connectNearest(n, 6, 90);
            legNodes_.push_back(n);
        }
        legDown_ = zb + legStandOffset_;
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
    // four-wheel drive: wheel groups the transfer case and the rear differential lock tie together
    frontDrive_.clear(); rearDrive_.clear(); rearPairs_.clear();
    for (std::size_t i = 0; i < wheels_.size(); ++i) {
        const AxleSpec& A = P.axles[static_cast<std::size_t>(wheels_[i].axle)];
        if (!A.driven) continue;
        (A.x > 0 ? frontDrive_ : rearDrive_).push_back(static_cast<int>(i));
    }
    for (std::size_t i = 0; i + 1 < wheels_.size(); i += 2) {
        const AxleSpec& A = P.axles[static_cast<std::size_t>(wheels_[i].axle)];
        if (A.driven && !A.selectable && A.x <= 0) rearPairs_.push_back({static_cast<int>(i), static_cast<int>(i + 1)});
    }
    xfer_ = TransferState{};
    lastSelector_ = -1; lastDiffSwitch_ = false;
    if (P.transfer.present) { xfer_.mode = xfer_.requested = P.transfer.startMode; }
    applyTransferState();
    updateFrame();
}

// ---------------------------------------------------------------- four-wheel drive (docs/FOURWD.md)

void Vehicle::applyTransferState() {
    const TransferSpec& T = prof_.transfer;
    if (!T.present) {
        for (auto& w : wheels_) w.driven = prof_.axles[static_cast<std::size_t>(w.axle)].driven;
        pt_.setTransferRatio(1.0);
        return;
    }
    xfer_.low = xfer_.mode == 2;
    xfer_.frontDriven = T.fullTime || xfer_.mode >= 1;
    xfer_.centreLocked = xfer_.mode >= 1;
    if (!T.rearDiffLock || (T.diffLockLowOnly && !xfer_.low)) xfer_.rearLocked = false;
    for (auto& w : wheels_) {
        const AxleSpec& A = prof_.axles[static_cast<std::size_t>(w.axle)];
        w.driven = A.driven && (!A.selectable || xfer_.frontDriven);
    }
    pt_.setTransferRatio(xfer_.low ? T.lowRatio : 1.0);
}

bool Vehicle::setTransferMode(int mode) {
    if (!prof_.transfer.present || mode < 0 || mode > 2) return false;
    xfer_.mode = xfer_.requested = mode; xfer_.pending = false;
    applyTransferState();
    return true;
}

void Vehicle::setRearDiffLock(bool on) {
    const TransferSpec& T = prof_.transfer;
    xfer_.rearLockRequested = on;
    xfer_.rearLocked = on && T.present && T.rearDiffLock && (!T.diffLockLowOnly || xfer_.low);
}

void Vehicle::setRemoteTransfer(int mode, bool rearLocked) {
    if (!prof_.transfer.present) return;
    xfer_.mode = xfer_.requested = std::max(0, std::min(2, mode));
    applyTransferState();
    xfer_.rearLocked = xfer_.rearLockRequested = rearLocked;
}

void Vehicle::transferControl(double dt, const DriverInputs& in, double fwdSpeed) {
    (void)dt;
    xfer_.refused = false; xfer_.refusedWhy.clear();
    const TransferSpec& T = prof_.transfer;
    if (!T.present) return;
    const double kph = std::fabs(fwdSpeed) * 3.6;
    bool fresh = false;
    if (in.transfer >= 0 && in.transfer != lastSelector_) {
        int r = std::max(0, std::min(2, in.transfer));
        if (r != xfer_.mode) { xfer_.requested = r; fresh = true; }
        else xfer_.requested = r;
    }
    lastSelector_ = in.transfer;
    if (xfer_.requested != xfer_.mode) {
        const auto& ps = pt_.state();
        bool rangeChange = (xfer_.requested == 2) != (xfer_.mode == 2);
        std::string why;
        if (rangeChange) {
            bool neutral = prof_.gearbox.type == TransmissionType::Automatic ? (ps.autoMode == 'N' || ps.autoMode == 'P') : (ps.gear == 0 || in.clutch > 0.75);
            if (kph > T.rangeShiftMaxKph) why = "stop the vehicle before changing between high and low range";
            else if (!neutral) why = prof_.gearbox.type == TransmissionType::Automatic ? "select N before changing between high and low range"
                                                                                       : "press the clutch before changing between high and low range";
        } else if (kph > T.highShiftMaxKph) {
            char b[96]; std::snprintf(b, sizeof b, "slow below %.0f km/h before changing %s", T.highShiftMaxKph, T.fullTime ? "the centre lock" : "between 2H and 4H");
            why = b;
        }
        if (why.empty()) { xfer_.mode = xfer_.requested; xfer_.pending = false; applyTransferState(); }
        else {
            xfer_.pending = true;
            if (fresh) { xfer_.refused = true; xfer_.refusedWhy = why; }
        }
    } else xfer_.pending = false;
    // rear differential lock: a held switch; it engages once the conditions allow
    if (in.diffLock != lastDiffSwitch_) {
        xfer_.rearLockRequested = in.diffLock;
        if (in.diffLock && !T.rearDiffLock) { xfer_.refused = true; xfer_.refusedWhy = "this vehicle has no rear differential lock"; }
        else if (in.diffLock && T.diffLockLowOnly && !xfer_.low) { xfer_.refused = true; xfer_.refusedWhy = "the rear differential lock works only in 4L"; }
    }
    lastDiffSwitch_ = in.diffLock;
    if (!xfer_.rearLockRequested) xfer_.rearLocked = false;
    else if (!xfer_.rearLocked && T.rearDiffLock && (!T.diffLockLowOnly || xfer_.low) && kph < T.diffLockMaxKph) xfer_.rearLocked = true;
    if (xfer_.rearLocked && T.diffLockLowOnly && !xfer_.low) xfer_.rearLocked = false;
}

// Rigid coupling of two wheel groups (locked centre or axle differential): the groups' mean
// speeds are made equal at the end of the step, conserving angular momentum, with the coupling
// torque capped at capNm. Within a group the wheels keep their own speeds (open differentials).
void Vehicle::lockWheels(const std::vector<int>& a, const std::vector<int>& b, double capNm, double dt) {
    if (a.empty() || b.empty()) return;
    double ia = 0, ib = 0, wa = 0, wb = 0;
    for (int i : a) { const Wheel& w = wheels_[static_cast<std::size_t>(i)]; ia += w.inertia; wa += w.omega * w.inertia; }
    for (int i : b) { const Wheel& w = wheels_[static_cast<std::size_t>(i)]; ib += w.inertia; wb += w.omega * w.inertia; }
    if (ia <= 0 || ib <= 0) return;
    wa /= ia; wb /= ib;
    double target = (ia * wa + ib * wb) / (ia + ib);
    double J = clamp(ia * (target - wa), -capNm * dt, capNm * dt);   // angular impulse moved from b to a
    for (int i : a) wheels_[static_cast<std::size_t>(i)].omega += J / ia;
    for (int i : b) wheels_[static_cast<std::size_t>(i)].omega -= J / ib;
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

void Vehicle::blowout(int i) {
    // A blowout deflates the tyre at once: the tread comes off the bead, the rim nearly touches the
    // road and the flailing tyre drags hard for a moment, pulling the vehicle towards that side.
    // Solid road wheels (tracks) cannot blow out; run-flat inserts keep the behaviour of a puncture.
    if (i < 0 || i >= static_cast<int>(wheels_.size())) return;
    Wheel& w = wheels_[static_cast<std::size_t>(i)];
    if (w.blownOut || prof_.tracks.enabled) return;
    if (prof_.runFlat) { puncture(i); w.blowoutTimer = 0.3; return; }
    w.tyre = prof_.axles[static_cast<std::size_t>(w.axle)].tyre;   // from the healthy tyre, even if already punctured
    w.punctured = true; w.blownOut = true;
    w.tyre.verticalStiffness *= 0.12; w.tyre.mu *= 0.45; w.tyre.radius *= 0.84; w.tyre.peakSlipAngle *= 2.4;
    w.blowoutTimer = 0.8;   // PROVISIONAL duration of the drag transient
}

std::vector<int> Vehicle::nearestChassisNodes(const Vec3& bodyPoint, int count) const {
    Vec3 p = bodyToWorld(bodyPoint);
    std::vector<std::pair<double, int>> d;
    for (int c : chassis_) d.push_back({(body_.nodes[static_cast<std::size_t>(c)].pos - p).length2(), c});
    std::sort(d.begin(), d.end());
    std::vector<int> out;
    for (int k = 0; k < count && k < static_cast<int>(d.size()); ++k) out.push_back(d[static_cast<std::size_t>(k)].second);
    return out;
}

void Vehicle::setTyrePressure(double kpa) {
    for (auto& w : wheels_) {
        if (prof_.tracks.enabled) return;
        const TyreParams& base = prof_.axles[static_cast<std::size_t>(w.axle)].tyre;
        double p0 = base.pressureKpa > 0 ? base.pressureKpa : (base.dual ? 690.0 : 250.0);
        double p = clamp(kpa, 0.4 * p0, 1.3 * p0);
        double k = std::pow(p / p0, 0.7);   // carcass + air stiffness, roughly
        w.tyre.pressureKpa = p;
        w.tyre.verticalStiffness = base.verticalStiffness * k * (w.blownOut ? 0.12 : (w.punctured ? (prof_.runFlat ? 0.7 : 0.25) : 1.0));
    }
}

double Vehicle::wheelSpecKpa(int i) const {
    if (i < 0 || i >= static_cast<int>(wheels_.size())) return 0;
    const TyreParams& base = prof_.axles[static_cast<std::size_t>(wheels_[static_cast<std::size_t>(i)].axle)].tyre;
    return base.pressureKpa > 0 ? base.pressureKpa : (base.dual ? 690.0 : 250.0);
}

double Vehicle::wheelPressureKpa(int i) const {
    if (i < 0 || i >= static_cast<int>(wheels_.size())) return 0;
    const TyreParams& t = wheels_[static_cast<std::size_t>(i)].tyre;
    return t.pressureKpa > 0 ? t.pressureKpa : wheelSpecKpa(i);
}

void Vehicle::setWheelPressureFactor(int i, double factor) {
    if (i < 0 || i >= static_cast<int>(wheels_.size()) || prof_.tracks.enabled) return;
    Wheel& w = wheels_[static_cast<std::size_t>(i)];
    const TyreParams& base = prof_.axles[static_cast<std::size_t>(w.axle)].tyre;
    double p0 = wheelSpecKpa(i);
    double p = clamp(factor, 0.3, 1.3) * p0;
    double k = std::pow(p / p0, 0.7);
    w.tyre.pressureKpa = p;
    w.tyre.verticalStiffness = base.verticalStiffness * k * (w.blownOut ? 0.12 : (w.punctured ? (prof_.runFlat ? 0.7 : 0.25) : 1.0));
    // a soft tyre also squirms: a little less cornering stiffness (PROVISIONAL)
    if (!w.punctured) w.tyre.peakSlipAngle = base.peakSlipAngle * (p < p0 ? 1.0 + 0.6 * (1.0 - p / p0) : 1.0);
}

void Vehicle::setWheelGripFactor(int i, double factor) {
    if (i < 0 || i >= static_cast<int>(wheels_.size()) || prof_.tracks.enabled) return;
    Wheel& w = wheels_[static_cast<std::size_t>(i)];
    if (w.punctured) return;
    w.tyre.mu = prof_.axles[static_cast<std::size_t>(w.axle)].tyre.mu * clamp(factor, 0.3, 1.0);
}

void Vehicle::setFuel(double litres) {
    fuelL_ = clamp(litres, 0.0, prof_.fuelTankL);
    // a petrol engine restarts once there is fuel again; a diesel that ran dry keeps its airlock
    // until the fuel system is bled (bleedFuel)
    if (!prof_.engine.diesel) airlock_ = false;
}

double Vehicle::tyrePressure() const {
    if (wheels_.empty()) return 0;
    const TyreParams& t = wheels_[0].tyre;
    return t.pressureKpa > 0 ? t.pressureKpa : (t.dual ? 690.0 : 250.0);
}

void Vehicle::repair() {
    Faults f; faults_ = f;
    water_.hydrolocked = false; water_.brakeWet = 0;
    servoReserve_ = 1.0; servoPedalDown_ = false;
    pt_.setNoFire(false);
    for (auto& w : wheels_) {
        if (w.punctured) { w.tyre = prof_.axles[static_cast<std::size_t>(w.axle)].tyre; w.punctured = false; }
        w.blownOut = false; w.blowoutTimer = 0;
    }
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
    if (trailer_) {
        // a combination arrives as tractor nodes/wheels followed by the trailer's
        std::size_t nn = body_.nodes.size(), nw = wheels_.size();
        if (nodePositions.size() > nn) {
            std::vector<Vec3> tn(nodePositions.begin() + static_cast<std::ptrdiff_t>(nn), nodePositions.end());
            std::vector<std::array<double, 3>> tw;
            if (wheels.size() > nw) tw.assign(wheels.begin() + static_cast<std::ptrdiff_t>(nw), wheels.end());
            VehicleTelemetry tt = trailer_->tel_;
            trailer_->applyRemoteState(tn, tw, tt, DriverInputs{});
            trailer_->tel_.yaw = std::atan2(trailer_->frame_.c0.y, trailer_->frame_.c0.x);
        }
    }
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
    if (trailer_) hitch_.articulation = wrapAngle(std::atan2(frame_.c0.y, frame_.c0.x) - std::atan2(trailer_->frame_.c0.y, trailer_->frame_.c0.x));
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
    if (prof_.towed()) { towedControl(dt, time); return; }
    in_ = in;
    if (in_.blackout) { in_.headlights = false; in_.highBeam = false; in_.fogLights = false; }   // blackout switch: no white light
    const auto& S = prof_.steering;
    // Steering: absolute wheel angle clamped to the vehicle's lock, rate-limited by the rack/assist.
    double lock = S.lockToLockDeg / 2;
    double target = clamp(in.steeringWheelDeg, -lock, lock);
    // Engine failure: the engine-driven power-steering pump stops with the engine.
    const bool assistLost = faults_.steeringAssistLoss || (faults_.engineFailure && !pt_.state().running);
    double rate = S.rateDegPerSec * (assistLost ? 0.5 : 1.0) * dt;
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

    // A blown front tyre drags the wheels towards its side through the steering compliance: a sharp
    // tug just after the blowout, then a steady pull the driver has to hold. PROVISIONAL angles.
    double blowSteer = 0, blowTug = 0;
    for (const auto& w : wheels_) if (w.steer && w.blownOut) {
        blowSteer += w.side * deg2rad(w.blowoutTimer > 0 ? 2.5 : 0.8);
        if (w.blowoutTimer > 0) blowTug += w.side * 8.0;   // [N m] at the steering wheel
    }
    if (blowSteer != 0) for (auto& w : wheels_) if (w.steer) w.steerAngle += blowSteer;

    if (prof_.tracks.enabled) controlUpdateTracked(dt, delta);
    if (faults_.engineStall) { pt_.forceStall(); faults_.engineStall = false; }
    // Fuel (docs/PREDRIVE.md). Use: specific consumption of the work the combustion does, PROVISIONAL
    // typical figures (diesel ~0.205, petrol ~0.245 kg/kWh on gross power), density 0.835 / 0.745 kg/L.
    {
        const bool diesel = prof_.engine.diesel;
        double kgPerJ = (diesel ? 0.205 : 0.245) / 3.6e6;
        double litres = pt_.state().grossPowerW * kgPerJ / (diesel ? 0.835 : 0.745) * dt * fuelRate_;
        if (litres > 0 && fuelL_ > 0) {
            fuelUsed_ += std::min(litres, fuelL_);
            fuelL_ = std::max(0.0, fuelL_ - litres);
            if (fuelL_ <= 0 && diesel) airlock_ = true;   // a diesel that runs dry draws air into the injection pump
        }
    }
    const bool starved = fuelStarved();
    pt_.setNoFire(faults_.engineFailure || starved);
    if ((faults_.engineFailure || starved) && pt_.state().running) pt_.forceStall();
    // pre-drive check defects on the driver's controls (docs/PREDRIVE.md)
    if (faults_.lightsFailed) { in_.headlights = false; in_.highBeam = false; }
    if (faults_.indicatorsFailed) { in_.indicatorLeft = false; in_.indicatorRight = false; in_.hazard = false; }
    if (faults_.hornFailed) in_.horn = false;
    if (faults_.wipersFailed) in_.wipers = 0;
    waterControl(dt);

    // Vehicle speed along heading.
    Vec3 v = body_.averageVelocity();
    double fwd = v.dot(frame_.c0);

    // Brake effectiveness after faults: fade (optionally progressive), fluid loss, and the vacuum
    // servo running out once a failed engine stops (hydraulic brakes only; air brakes have their own
    // reserve in the powertrain model). Figures are PROVISIONAL training values (docs/FAULTS.md).
    Faults& F = faults_;
    if (F.brakeFadeRamp > 0 && std::fabs(F.brakeFade - F.brakeFadeTarget) > 1e-6) {
        double step = dt * (1.0 - F.brakeFadeTarget) / F.brakeFadeRamp;
        F.brakeFade += clamp(F.brakeFadeTarget - F.brakeFade, -step, step);
    }
    double brakeFactor = F.brakeFade * clamp(F.brakeFluidFactor, 0.0, 1.0);
    if (F.brakeFailure) brakeFactor *= 0.05;
    if (!prof_.brakes.airBrakes) {
        bool down = in.brake > 0.3;
        if (F.engineFailure && !pt_.state().running) {
            if (down && !servoPedalDown_) servoReserve_ = std::max(0.0, servoReserve_ - 0.34);   // about three assisted applications
        } else servoReserve_ = std::min(1.0, servoReserve_ + dt * 0.5);
        servoPedalDown_ = down;
        brakeFactor *= 0.3 + 0.7 * servoReserve_;   // unassisted pedal: about 30 % of normal braking
    }
    // Stuck throttle holds the pedal open while the ignition is on; limp mode cuts engine power.
    double throttle = in.throttle;
    if (F.stuckThrottle > 0 && in.ignition) throttle = std::max(throttle, F.stuckThrottle);
    throttle *= clamp(F.powerFactor, 0.0, 1.0);
    // the last litre: the pick-up sucks air in turns and the engine surges (PROVISIONAL reserve)
    if (fuelL_ > 0 && fuelL_ < std::min(1.0, 0.01 * prof_.fuelTankL)) throttle *= 0.35 + 0.65 * std::fabs(std::sin(time * 2.3));

    pt_.controlUpdate(dt, throttle, in.clutch, in.brake, in.gear, in.shiftUp, in.shiftDown, in.autoSelector,
                      in.ignition, in.starter && !water_.hydrolocked && !F.batteryFlat, fwd, brakeFactor);
    transferControl(dt, in, fwd);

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
    double assist = assistLost ? 0.0 : S.assist;
    double swTorque = -kingpin / ratio * (1.0 - 0.85 * assist);  // + = pushes wheel to the left
    double park = clamp(1.0 - tel_.speed / 4.0, 0.0, 1.0) * frontLoad * 0.0009 * (1.0 - 0.85 * assist);
    double steerRate = (target - steerWheelDeg_);
    swTorque -= park * std::tanh(steerRate * 0.2);
    if (std::fabs(in.steeringWheelDeg) > lock) swTorque -= sign(in.steeringWheelDeg) * 25.0 * std::min(1.0, (std::fabs(in.steeringWheelDeg) - lock) / 10.0);
    swTorque += blowTug;
    ffbSmoothed_ = ffbSmoothed_ * 0.6 + swTorque * 0.4;
    tel_.ffbTorqueNm = ffbSmoothed_;

    if (trailer_) {
        // Landing legs wind towards their target; the trailer's brakes follow the tractor's air
        // system through the lines: service brakes with the pedal, spring brakes when the lines are
        // off, the trailer park valve is applied or the tractor's air is low.
        HitchState& h = hitch_;
        double step = dt / std::max(0.5, trailer_->prof_.coupling.legsTime);
        h.legs += clamp(h.legsTarget - h.legs, -step, step);
        const auto& tps = pt_.state();
        bool lines = h.linesConnected && h.coupled;
        bool spring = !lines || h.trailerBrake || tps.springBrakesApplied;
        trailer_->setTowedBrakes(lines ? tps.brakePressure : 0.0, spring);
        trailer_->towedControl(dt, time);
    }
}

void Vehicle::towedControl(double dt, double time) {
    in_ = DriverInputs{};
    auto& st = pt_.state();
    st.brakePressure = towService_;
    st.springBrakesApplied = towSpring_;
    Vec3 v = body_.averageVelocity();
    double fwd = v.dot(frame_.c0);
    tel_.time = time; tel_.position = pos_; tel_.velocity = v;
    tel_.speed = v.length(); tel_.speedKph = tel_.speed * 3.6; tel_.forwardSpeed = fwd;
    if (havePrev_) {
        Vec3 ab = frame_.transposeMul((v - prevVel_) / dt + Vec3{0, 0, kGravity});
        tel_.accelBody = tel_.accelBody * 0.7 + ab * 0.3;
    }
    prevVel_ = v; prevFrame_ = frame_; havePrev_ = true;
    tel_.yaw = std::atan2(frame_.c0.y, frame_.c0.x);
    tel_.pitch = std::asin(clamp(frame_.c0.z, -1.0, 1.0));
    tel_.roll = std::atan2(frame_.c1.z, frame_.c2.z);
}

// ---------------------------------------------------------------- physics (2 kHz)

void Vehicle::physicsStep(double dt, const Terrain& t) {
    if (prof_.tracks.enabled) { physicsStepTracked(dt, t); return; }
    physicsForces(dt, t);
    for (auto& ef : extForces_) body_.nodes[static_cast<std::size_t>(ef.first)].force += ef.second;
    extForces_.clear();
    if (trailer_) { trailer_->physicsForces(dt, t); hitchForces(dt, t); }
    body_.integrate(dt);
    if (trailer_) trailer_->body_.integrate(dt);
}

void Vehicle::physicsForces(double dt, const Terrain& t) {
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
    waterForces(t);

    // Tyres.
    double drivenOmega = 0, drivenLoad = 0, drivenInertia = 0; int nDriven = 0;
    const auto& ps = pt_.state();
    for (auto& w : wheels_) {
        Node& hub = body_.nodes[static_cast<std::size_t>(w.hub)];
        double R = w.tyre.radius;
        Vec3 n = t.normal(hub.pos.x, hub.pos.y);
        double gh = t.height(hub.pos.x, hub.pos.y);
        if (!t.potholes().empty()) gh -= t.potholeDip(hub.pos.x, hub.pos.y, R);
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
        double rollK = t.rolling(hub.pos.x, hub.pos.y);
        if (surfaceProps(w.surface).sinkage > 0)
            rollK += softSoilRolling(w.surface, t.isWet(hub.pos.x, hub.pos.y), w.tyre.pressureKpa > 0 ? w.tyre.pressureKpa : (w.tyre.dual ? 690.0 : 250.0));
        if (w.blownOut) rollK += 0.10;                                   // running on a flat: rim and carcass drag
        if (w.blowoutTimer > 0) { rollK += 0.5; w.blowoutTimer -= dt; }   // flailing tread just after the blowout
        double roll = -rollK * fz * std::tanh(vx / 0.3);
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
    if (prof_.towed()) legForces(t);
    else if (nDriven > 0) driveTotal = pt_.physicsStep(dt, drivenOmega / nDriven, drivenLoad, drivenInertia);
    else pt_.physicsStep(dt, 0, 0, 0);

    // Wheel spin integration with brake stiction.
    bool parkLock = prof_.gearbox.type == TransmissionType::Automatic && ps.autoMode == 'P';
    double hbIn = std::max(in_.handbrake * clamp(faults_.handbrakeFactor, 0.0, 1.0), ps.springBrakesApplied ? 1.0 : 0.0);
    double rearX = rearAxleX();
    for (auto& w : wheels_) {
        double effR = w.tyre.radius;
        double tTyre = -w.ts.fx * effR;
        w.driveTorque = w.driven && nDriven ? driveTotal / nDriven : 0;
        double pressure = ps.brakePressure * (w.absRelease ? 0.55 : 1.0);
        double tb = pressure * w.brakeMax * water_.brakeFactor();
        if (prof_.towed() || std::fabs(prof_.axles[static_cast<std::size_t>(w.axle)].x - rearX) < 0.8) tb += hbIn * prof_.brakes.handbrakeTorque;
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
    // Four-wheel drive: a part-time 4H/4L or a locked centre differential turns the front and rear
    // propeller shafts together; a rear differential lock turns both rear wheels together.
    // PLACEHOLDER capacity: well above the tyre torque, so the couplings act as rigid shafts.
    if (prof_.transfer.present) {
        if (xfer_.centreLocked && xfer_.frontDriven) lockWheels(frontDrive_, rearDrive_, 60000, dt);
        if (xfer_.rearLocked) for (auto& pr : rearPairs_) lockWheels({pr[0]}, {pr[1]}, 30000, dt);
    }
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
    if (trailer_) {
        std::uint64_t th = trailer_->stateHash(); double td; std::memcpy(&td, &th, 8); mix(td);
        mix(hitch_.coupled ? 1.0 : 0.0); mix(hitch_.legs); mix(hitch_.linesConnected ? 1.0 : 0.0); mix(hitch_.trailerBrake ? 1.0 : 0.0);
    }
    return h;
}


// ---------------------------------------------------------------- articulation

void Vehicle::applyYawCouple(double mz) {
    Vec3 d = groupAvg(body_, frontGroup_) - groupAvg(body_, rearGroup_);
    double d2 = d.length2();
    if (d2 < 1e-6) return;
    Vec3 f = (frame_.c2 * mz).cross(d) / d2;
    for (int i : frontGroup_) body_.nodes[static_cast<std::size_t>(i)].force += f / static_cast<double>(frontGroup_.size());
    for (int i : rearGroup_) body_.nodes[static_cast<std::size_t>(i)].force -= f / static_cast<double>(rearGroup_.size());
}

Vec3 Vehicle::fifthWheelWorld() const {
    if (fifthNode_ >= 0) return body_.nodes[static_cast<std::size_t>(fifthNode_)].pos;
    return bodyToWorld({prof_.coupling.fifthWheelX, 0, prof_.coupling.fifthWheelHeight});
}

Vec3 Vehicle::kingpinWorld() const {
    if (kingpinNode_ >= 0) return body_.nodes[static_cast<std::size_t>(kingpinNode_)].pos;
    return bodyToWorld({prof_.coupling.kingpinX, 0, prof_.coupling.kingpinHeight});
}

void Vehicle::legForces(const Terrain& t) {
    // Landing legs: a foot below each leg node, extended (legs = 1) or wound up by `raise`.
    double ext = legDown_ - (1.0 - hitch_.legs) * prof_.coupling.legsRaise;
    for (int li : legNodes_) {
        Node& n = body_.nodes[static_cast<std::size_t>(li)];
        Vec3 foot = n.pos - frame_.c2 * ext;
        double gz = t.height(foot.x, foot.y);
        double pen = gz - foot.z;
        if (pen <= 0) continue;
        double fz = std::max(0.0, 1.5e6 * pen - 3.0e4 * n.vel.z);
        Vec3 vt{n.vel.x, n.vel.y, 0};
        double sp = vt.length();
        Vec3 ft;
        if (sp > 1e-6) ft = vt * (-std::min(0.7 * fz, 6.0e4 * sp) / sp);
        n.force += Vec3{0, 0, fz} + ft;
    }
}

void Vehicle::hitchForces(double dt, const Terrain& t) {
    Vehicle& tr = *trailer_;
    HitchState& h = hitch_;
    const CouplingSpec& C = tr.prof_.coupling;
    tr.hitch_.legs = h.legs;
    if (fifthNode_ < 0 || tr.kingpinNode_ < 0) return;
    Node& a = body_.nodes[static_cast<std::size_t>(fifthNode_)];
    Node& b = tr.body_.nodes[static_cast<std::size_t>(tr.kingpinNode_)];
    Vec3 rel = frame_.transposeMul(b.pos - a.pos);
    h.kingpinLong = rel.x; h.kingpinLat = rel.y; h.kingpinDz = rel.z;
    double art = wrapAngle(std::atan2(frame_.c0.y, frame_.c0.x) - std::atan2(tr.frame_.c0.y, tr.frame_.c0.x));
    h.articulationRate = haveArtic_ ? h.articulationRate * 0.98 + 0.02 * wrapAngle(art - prevArtic_) / dt : 0.0;
    prevArtic_ = art; haveArtic_ = true;
    h.articulation = art;
    double jk = deg2rad(std::min(C.jackknifeDeg, prof_.coupling.jackknifeDeg > 0 ? prof_.coupling.jackknifeDeg : C.jackknifeDeg));
    if (h.coupled && !jackknifeActive_ && std::fabs(art) > jk) {
        jackknifeActive_ = true;
        char buf[64]; std::snprintf(buf, sizeof buf, "articulation %.0f deg", rad2deg(std::fabs(art)));
        hitchEvents_.push_back({"jackknife", buf});
    } else if (jackknifeActive_ && std::fabs(art) < jk - deg2rad(10)) jackknifeActive_ = false;

    h.forceLong = 0; h.forceVert = 0; h.onPlate = false;
    if (!h.coupled) {
        // Uncoupled: the fifth-wheel plate supports the trailer's skid plate when it is underneath
        // (the trailer rides up the plate if it stands slightly low), and the jaws lock when the
        // kingpin reaches them inside the throat.
        Vec3 relT = tr.frame_.transposeMul(a.pos - b.pos);   // fifth wheel in trailer frame, from the kingpin
        double front = tr.prof_.length / 2 - C.kingpinX;
        bool under = relT.x > -1.6 && relT.x < front + 0.1 && std::fabs(relT.y) < 0.9;
        if (under && relT.z > 0) {
            if (relT.z > C.lowHitchTol && !strikeReported_ && relT.x > front - 0.6) {
                strikeReported_ = true;
                hitchEvents_.push_back({"coupling_strike", "fifth wheel struck the trailer front (trailer too low)"});
            }
            Vec3 zt = tr.frame_.c2;
            double closing = (a.vel - b.vel).dot(zt);
            double f = clamp(5.0e6 * relT.z + 2.0e4 * closing, 0.0, 3.0e5);
            b.force += zt * f; a.force -= zt * f;
            h.onPlate = f > 0; h.forceVert = f;
        }
        if (releaseLatch_ && (rel.x < -0.6 || rel.x > 1.0 || std::fabs(rel.y) > 0.5)) releaseLatch_ = false;
        if (!releaseLatch_ && std::fabs(rel.y) < C.captureLateral && rel.x > -0.03 && rel.x < 0.3) {
            if (rel.z > C.highHitchTol) {
                if (!highHitchReported_) {
                    highHitchReported_ = true;
                    char buf[96]; std::snprintf(buf, sizeof buf, "kingpin %.2f m above the fifth wheel: passed over the jaws", rel.z);
                    hitchEvents_.push_back({"high_hitch", buf});
                }
            } else if (rel.z > -C.lowHitchTol) {
                h.coupled = true; h.engage = 0; h.dropped = false;
                char buf[96]; std::snprintf(buf, sizeof buf, "jaws locked (lateral %.2f m, height %.2f m)", rel.y, rel.z);
                hitchEvents_.push_back({"coupled", buf});
            }
        }
        if (rel.x < -1.5 || rel.x > 2.0) { highHitchReported_ = false; strikeReported_ = false; }
        // trailer front on the ground: wound-up legs with nothing underneath
        if (!h.dropped && !h.onPlate) {
            double above = b.pos.z - t.height(b.pos.x, b.pos.y);
            if (above < 0.55 * C.kingpinHeight) {
                h.dropped = true;
                hitchEvents_.push_back({"trailer_dropped", "trailer front fell: landing legs not lowered"});
            }
        }
    } else {
        h.engage = std::min(1.0, h.engage + dt / 0.4);
        Vec3 d = b.pos - a.pos, dv = b.vel - a.vel;
        Vec3 F = (d * 4.0e7 + dv * 5.0e4) * h.engage;
        double cap = 6.0e5 * h.engage + 1.0;
        if (h.engage < 1.0 && F.length() > cap) F = F * (cap / F.length());
        a.force += F; b.force -= F;
        h.forceLong = (F * -1.0).dot(frame_.c0);   // tension on the trailer along the tractor heading
        h.forceVert = -F.z;
        // The fifth-wheel plate resists relative roll; pitch about the plate trunnions is free.
        double rollA = std::atan2(frame_.c1.z, frame_.c2.z), rollB = std::atan2(tr.frame_.c1.z, tr.frame_.c2.z);
        double rr = wrapAngle(rollB - rollA);
        double rate = (rr - prevRelRoll_) / dt; prevRelRoll_ = rr;
        double M = (3.0e6 * rr + 1.5e5 * rate) * h.engage;
        applyCouple(frame_.c0 * M);
        tr.applyCouple(tr.frame_.c0 * (-M));
        // Mechanical stop: the trailer front corner meets the cab.
        double lim = deg2rad(std::min(C.maxArticulationDeg, prof_.coupling.maxArticulationDeg));
        if (std::fabs(art) > lim) {
            double ex = std::fabs(art) - lim;
            double mz = sign(art) * 8.0e6 * ex + 4.0e5 * h.articulationRate;
            applyYawCouple(-mz);
            tr.applyYawCouple(mz);
        }
    }
}

void Vehicle::attachTrailer(const VehicleProfile& tp, const Terrain& t, bool coupled, double x, double y, double heading, double kpH) {
    trailer_ = std::make_unique<Vehicle>(tp);
    hitch_ = HitchState{};
    haveArtic_ = false; highHitchReported_ = strikeReported_ = jackknifeActive_ = false; releaseLatch_ = false;
    const CouplingSpec& C = tp.coupling;
    if (coupled && fifthNode_ >= 0) {
        Vec3 fw = fifthWheelWorld();
        heading = std::atan2(frame_.c0.y, frame_.c0.x);
        x = fw.x - std::cos(heading) * C.kingpinX;
        y = fw.y - std::sin(heading) * C.kingpinX;
        kpH = fw.z - t.height(fw.x, fw.y) - 0.01;
    }
    if (kpH <= 0) kpH = C.kingpinHeight;
    // Extend the legs so the kingpin stands at kpH (the rear rests on the axle group).
    double xg = trailer_->axleGroupX();
    double lever = std::fabs(C.kingpinX - xg) > 0.5 ? (C.legsX - xg) / (C.kingpinX - xg) : 1.0;
    trailer_->legStandOffset_ = (kpH - C.kingpinHeight) * lever;
    trailer_->hitch_.legs = 1.0;
    trailer_->setTowedBrakes(0, true);
    trailer_->spawn(t, x, y, heading);
    trailer_->standingFrontZ_ = kpH;
    hitch_.legs = hitch_.legsTarget = 1.0;
    hitch_.trailerBrake = true;
    if (coupled) {
        hitch_.coupled = true; hitch_.engage = 0;
        hitch_.linesConnected = true; hitch_.trailerBrake = false;
        hitch_.legs = hitch_.legsTarget = 0.0;
        trailer_->hitch_.legs = 0.0;
        DriverInputs hold; hold.brake = 1; hold.handbrake = 1;
        for (int i = 0; i < 2400; ++i) {
            if (i % 20 == 0) controlUpdate(0.01, hold, 0);
            physicsStep(0.0005, t);
        }
        body_.zeroVelocities(); trailer_->body_.zeroVelocities();
        for (auto& w : wheels_) { w.omega = 0; w.ts = TyreState{}; }
        for (auto& w : trailer_->wheels_) { w.omega = 0; w.ts = TyreState{}; }
        pt_.reset();
        havePrev_ = false; trailer_->havePrev_ = false;
        hitch_.engage = 1.0;
    }
    trailer_->updateFrame();
    haveArtic_ = false;
}

bool Vehicle::trailerCommand(const std::string& action, std::string* reason) {
    auto fail = [&](const char* r) { if (reason) *reason = r; return false; };
    if (!trailer_) return fail("no trailer");
    HitchState& h = hitch_;
    if (action == "release") {
        if (!h.coupled) return fail("not coupled");
        if (tel_.speed > 0.3) return fail("vehicle moving: stop before pulling the release handle");
        h.coupled = false; h.engage = 0;
        releaseLatch_ = true;   // lines stay as they are (assessed)
        char buf[128]; std::snprintf(buf, sizeof buf, "release handle pulled (legs %s, trailer brake %s, lines %s)",
                                     h.legs > 0.99 ? "down" : (h.legs < 0.01 ? "up" : "part-way"), h.trailerBrake ? "on" : "off",
                                     h.linesConnected ? "connected" : "disconnected");
        hitchEvents_.push_back({"uncoupled", buf});
        return true;
    }
    if (action == "legs_up") { h.legsTarget = 0; return true; }
    if (action == "legs_down") { h.legsTarget = 1; return true; }
    if (action == "lines_connect") {
        Vec3 d = trailer_->kingpinWorld() - fifthWheelWorld();
        if (!h.coupled && d.length() > 1.5) return fail("trailer out of reach of the lines");
        h.linesConnected = true; return true;
    }
    if (action == "lines_disconnect") { h.linesConnected = false; return true; }
    if (action == "brake_on") { h.trailerBrake = true; return true; }
    if (action == "brake_off") { h.trailerBrake = false; return true; }
    return fail("unknown trailer action");
}

}  // namespace ids
