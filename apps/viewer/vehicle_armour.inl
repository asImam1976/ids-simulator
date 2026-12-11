// IDS viewer - procedural models of protected (armoured wheeled) and tracked vehicles.
//
// Included by vehicle_model.cpp inside its anonymous namespace (uses MeshData, rgb, buildWheel,
// steeringMesh and VehicleVisual from there). Shapes are original and generic: a faceted hull
// built from cross-sections, thick armoured glass or periscope heads at the profile's vision
// blocks, hatches, fenders or track guards, and for tracked vehicles road wheels, sprocket,
// idler and a track drawn link by link (see drawTracks in vehicle_model.cpp). No manufacturer
// markings, no copied art.
//
// The driver's compartment is a closed box seen from inside, with openings only where the
// profile's "driver.vision" blocks are: the outside world is visible through the vision blocks
// alone, which is the restricted view the driver trains with. Hatch-up (head out) views do not
// draw the compartment.

struct HullSec {
    // half cross-section, y >= 0, from the bottom centre round to the roof centre
    std::vector<std::pair<double, double>> pts;
};

// Closed prism along x through the given stations; sec(x) must return the same point count everywhere.
void hullPrism(MeshData& m, const std::vector<double>& xs, const std::function<HullSec(double)>& sec, Color c, float rough, float metal) {
    std::vector<std::vector<Vec3>> rings;
    for (double x : xs) {
        HullSec h = sec(x);
        std::vector<Vec3> ring;
        for (auto& p : h.pts) ring.push_back({x, p.first, p.second});
        for (int i = static_cast<int>(h.pts.size()) - 2; i >= 1; --i) ring.push_back({x, -h.pts[static_cast<std::size_t>(i)].first, h.pts[static_cast<std::size_t>(i)].second});
        rings.push_back(ring);
    }
    auto centre = [](const std::vector<Vec3>& r) { Vec3 c; for (auto& p : r) c += p; return c / static_cast<double>(r.size()); };
    auto face = [&](const Vec3& a, const Vec3& b, const Vec3& cc, const Vec3& d, const Vec3& inside) {
        Vec3 n = (b - a).cross(cc - a);
        Vec3 fc = (a + b + cc + d) * 0.25;
        if (n.dot(fc - inside) < 0) m.quad(a, d, cc, b, c, rough, metal); else m.quad(a, b, cc, d, c, rough, metal);
    };
    for (std::size_t i = 0; i + 1 < rings.size(); ++i) {
        const auto& r0 = rings[i]; const auto& r1 = rings[i + 1];
        Vec3 in = (centre(r0) + centre(r1)) * 0.5;
        for (std::size_t k = 0; k < r0.size(); ++k) {
            std::size_t k1 = (k + 1) % r0.size();
            face(r0[k], r0[k1], r1[k1], r1[k], in);
        }
    }
    for (int e = 0; e < 2; ++e) {   // end caps (sections are convex)
        const auto& r = e ? rings.back() : rings.front();
        Vec3 cc = centre(r);
        Vec3 out = cc + Vec3{e ? 1.0 : -1.0, 0, 0};
        for (std::size_t k = 0; k < r.size(); ++k) {
            const Vec3& a = r[k]; const Vec3& b = r[(k + 1) % r.size()];
            Vec3 n = (a - cc).cross(b - cc);
            if (n.dot(out - cc) > 0) m.tri(cc, a, b, c, rough, metal); else m.tri(cc, b, a, c, rough, metal);
        }
    }
}

// Rectangle in a wall plane with rectangular holes (cells of the hole-edge grid outside every hole).
// The wall spans u in [u0,u1], v in [v0,v1]; P(u,v) maps to body coordinates; normal faces 'facing'.
struct Hole { double u0, u1, v0, v1; };
void wallWithHoles(MeshData& m, double u0, double u1, double v0, double v1, const std::vector<Hole>& holes,
                   const std::function<Vec3(double, double)>& P, const Vec3& facing, Color c, float rough) {
    std::vector<double> us{u0, u1}, vs{v0, v1};
    for (auto& h : holes) { us.push_back(std::clamp(h.u0, u0, u1)); us.push_back(std::clamp(h.u1, u0, u1)); vs.push_back(std::clamp(h.v0, v0, v1)); vs.push_back(std::clamp(h.v1, v0, v1)); }
    std::sort(us.begin(), us.end()); std::sort(vs.begin(), vs.end());
    for (std::size_t i = 0; i + 1 < us.size(); ++i)
        for (std::size_t j = 0; j + 1 < vs.size(); ++j) {
            double a = us[i], b = us[i + 1], cc = vs[j], d = vs[j + 1];
            if (b - a < 1e-6 || d - cc < 1e-6) continue;
            double um = 0.5 * (a + b), vm = 0.5 * (cc + d);
            bool inHole = false;
            for (auto& h : holes) if (um > h.u0 && um < h.u1 && vm > h.v0 && vm < h.v1) inHole = true;
            if (inHole) continue;
            Vec3 p0 = P(a, cc), p1 = P(b, cc), p2 = P(b, d), p3 = P(a, d);
            Vec3 n = (p1 - p0).cross(p2 - p0);
            if (n.dot(facing) < 0) m.quad(p0, p3, p2, p1, c, rough, 0); else m.quad(p0, p1, p2, p3, c, rough, 0);
        }
}

// Road wheel: twin steel discs with rubber tyres either side of the track's guide horns (axle along +y).
void roadWheelMesh(MeshData& m, double R, double w, bool hi) {
    int seg = hi ? 28 : 12;
    Color rubber = rgb(22, 22, 22), steel = rgb(70, 74, 62, kPaint), hub = rgb(60, 60, 58);
    for (double s : {-1.0, 1.0}) {
        double y0 = s * w * 0.08, y1 = s * w * 0.48;
        m.cyl({0, y0, 0}, {0, y1, 0}, R, R, seg, rubber, 0.9f, 0, false);
        m.cyl({0, y1, 0}, {0, y1 + s * 0.005, 0}, R - 0.05, R - 0.05, seg, steel, 0.6f, 0.2f, true);
        m.cyl({0, y0, 0}, {0, y0 - s * 0.005, 0}, R - 0.05, R - 0.05, seg, steel, 0.6f, 0.2f, true);
        // rubber tyre side walls
        for (int i = 0; i < seg; ++i) {
            double a0 = 2 * kPi * i / seg, a1 = 2 * kPi * (i + 1) / seg;
            auto P = [&](double r, double a) { return Vec3{r * std::cos(a), y1, r * std::sin(a)}; };
            m.quad(P(R - 0.05, a0), P(R - 0.05, a1), P(R, a1), P(R, a0), rubber, 0.9f, 0);
        }
        m.cyl({0, y1, 0}, {0, y1 + s * 0.05, 0}, R * 0.22, R * 0.18, hi ? 14 : 8, hub, 0.4f, 0.6f, true);
    }
}

// Sprocket (toothed) or idler wheel (axle along +y).
void sprocketMesh(MeshData& m, double R, double w, bool teeth, bool hi) {
    int seg = hi ? 30 : 12;
    Color steel = rgb(58, 60, 54), paint = rgb(70, 74, 62, kPaint);
    for (double s : {-1.0, 1.0}) {
        double y0 = s * w * 0.1, y1 = s * w * 0.4;
        m.cyl({0, y0, 0}, {0, y1, 0}, R * (teeth ? 0.9 : 1.0), R * (teeth ? 0.9 : 1.0), seg, teeth ? steel : paint, 0.5f, 0.4f, true);
        if (teeth) {
            int n = 12;
            for (int i = 0; i < n; ++i) {
                double a = 2 * kPi * i / n;
                Vec3 c{R * 0.95 * std::cos(a), 0.5 * (y0 + y1), R * 0.95 * std::sin(a)};
                m.box(c, {0.035, std::fabs(y1 - y0) * 0.5, 0.035}, Mat3::rotY(-a), steel, 0.5f, 0.5f);
            }
        }
        m.cyl({0, y1, 0}, {0, y1 + s * 0.06, 0}, R * 0.3, R * 0.25, hi ? 14 : 8, steel, 0.4f, 0.6f, true);
    }
}

// One track link in local coordinates: x along the run, y across, z outward from the wheels.
MeshData trackLinkMesh(double pitch, double width) {
    MeshData m;
    Color steel = rgb(48, 46, 42), pad = rgb(26, 26, 26);
    m.box({0, 0, 0.02}, {pitch * 0.44, width * 0.5, 0.02}, steel, 0.8f, 0.5f);           // shoe
    m.box({0, 0, 0.05}, {pitch * 0.12, width * 0.48, 0.012}, steel, 0.8f, 0.5f);         // grouser
    m.box({0, width * 0.25, 0.042}, {pitch * 0.3, width * 0.18, 0.008}, pad, 0.95f, 0);   // rubber pads
    m.box({0, -width * 0.25, 0.042}, {pitch * 0.3, width * 0.18, 0.008}, pad, 0.95f, 0);
    m.box({0, 0, -0.03}, {pitch * 0.18, 0.025, 0.035}, steel, 0.7f, 0.5f);                // guide horn
    return m;
}

void addGauges(VehicleVisual& vis) {
    MeshData sw = steeringMesh(0.2, 3);
    vis.steering = sw.upload();
    MeshData dial;
    for (int i = 0; i < 40; ++i) {
        double a0 = 2 * kPi * i / 40, a1 = 2 * kPi * (i + 1) / 40;
        dial.tri({0, 0, 0}, {0, 0.045 * std::cos(a0), 0.045 * std::sin(a0)}, {0, 0.045 * std::cos(a1), 0.045 * std::sin(a1)}, rgb(18, 22, 30, kGlow), 0.4f, 0);
    }
    for (int t = 0; t <= 10; ++t) {
        double a = kPi * 1.25 - t * kPi * 1.5 / 10;
        Vec3 dd{0, std::cos(a), std::sin(a)}, tn{0, -std::sin(a), std::cos(a)};
        Vec3 p0 = dd * 0.034 + Vec3{-0.001, 0, 0}, p1 = dd * 0.043 + Vec3{-0.001, 0, 0};
        dial.quad(p0 - tn * 0.0015, p0 + tn * 0.0015, p1 + tn * 0.0015, p1 - tn * 0.0015, rgb(230, 230, 230, kGlow), 0.4f, 0);
    }
    vis.dial = dial.upload();
    MeshData nd;
    nd.quad({-0.002, -0.002, -0.004}, {-0.002, 0.002, -0.004}, {-0.002, 0.0008, 0.04}, {-0.002, -0.0008, 0.04}, rgb(255, 110, 20, kGlow), 0.4f, 0);
    vis.needle = nd.upload();
    vis.hasSteering = true;
}

void buildArmouredVisual(VehicleVisual& vis, const ids::VehicleProfile& prof, bool hi) {
    const ids::Json& rj = prof.raw["render"];
    std::string hull = rj.get("hull", prof.tracks.enabled ? "tracked_apc" : "mrap");
    const bool tracked = prof.tracks.enabled;
    const double L = prof.length, W = prof.width, H = prof.height;
    const double x0 = -L / 2, x1 = L / 2, zf = prof.frameHeight;
    const Vec3 eye = prof.driverEye;
    Color P = rgb(90, 96, 70, kPaint);                         // body paint (colour from the profile)
    Color dark = rgb(30, 31, 28), steel = rgb(60, 62, 56), glassC = rgb(26, 34, 32);
    MeshData body, extras, inner, glass;   // glass: single-sided, so it is see-through from inside

    // hull top along x from the body sections
    auto topAt = [&](double x) {
        if (prof.sections.empty()) return H;
        const ids::VehicleProfile::Section* best = &prof.sections[0];
        double bd = 1e9;
        for (auto& s : prof.sections) {
            if (x >= s.xFrom - 1e-6 && x <= s.xTo + 1e-6) return s.top;
            double d = std::min(std::fabs(x - s.xFrom), std::fabs(x - s.xTo));
            if (d < bd) { bd = d; best = &s; }
        }
        return best->top;   // beyond the listed sections (rounding at the ends): nearest section
    };
    double cabFront = x1, cabTop = H;   // highest section = crew cab / hull roof
    if (!prof.sections.empty()) {
        const auto* best = &prof.sections[0];
        for (auto& s : prof.sections) if (s.top > best->top) best = &s;
        cabFront = best->xTo; cabTop = best->top;
    }

    std::function<double(double)> frontFaceX = [&](double) { return x1; };
    std::function<double(double)> sideY = [&](double) { return W / 2; };
    std::function<double(double)> hullTop = topAt;   // roof height incl. sloped front plates

    if (!tracked) {
        // ---------------- wheeled protected vehicle (MRAP, light armoured, 8x8 APC)
        double trackW = prof.axles.empty() ? 1.9 : prof.axles[0].track;
        double tyreW = prof.axles.empty() ? 0.35 : prof.axles[0].tyre.width;
        double yl = std::min(W / 2 - 0.05, trackW / 2 - tyreW / 2 - 0.1);   // lower hull between the wheels
        double yw = W / 2 - 0.02;
        bool apc = hull == "apc";
        double zs = apc ? zf + 0.55 : zf + 0.55;                               // top of the lower (V) hull
        // Shape parameters (render block; defaults give the original generic shapes)
        double rake = rj.get("windscreen_rake", apc ? 0.0 : 0.28);            // windscreen rake
        double noseLen = std::max(0.2, rj.get("nose_length", apc ? 1.3 : 0.45));   // sloped nose / bow plate
        double taper = rj.get("side_taper", apc ? 0.4 : 0.22);                // upper side walls lean in by this much
        double zBelt = apc ? cabTop - 0.55 : cabTop - 0.72;
        auto sec = [&](double x) {
            HullSec h;
            bool bonnet = !apc && x > cabFront + 0.02;
            double top = bonnet ? topAt(x) : cabTop;
            double belt = bonnet ? top - 0.12 : zBelt;
            double yr = bonnet ? yw - 0.22 : yw - taper;
            // nose: bonnet / bow slopes down at the front
            double nose = std::clamp((x - (x1 - noseLen)) / noseLen, 0.0, 1.0);
            double zb = zf + (apc ? 0.55 : 0.25) * nose;
            if (bonnet) { top -= 0.18 * nose; belt -= 0.18 * nose; }
            if (apc) { top -= (top - zs - 0.05) * nose * 0.75; belt = std::min(belt, top - 0.05); }
            double ylx = yl * (1 - 0.15 * nose);
            h.pts = {{0, zb}, {ylx * 0.85, zb + 0.18}, {ylx, zs - 0.08}, {yw, zs}, {yw, std::max(zs + 0.02, belt)}, {std::min(yr, yw), std::max(zs + 0.04, top)}, {0, std::max(zs + 0.04, top)}};
            return h;
        };
        std::vector<double> xs{x0, x0 + 0.05};
        if (!apc) {
            xs.push_back(cabFront - rake); xs.push_back(cabFront); xs.push_back(cabFront + 0.05);
        }
        for (int i = 0; i <= 6; ++i) xs.push_back(std::max(xs.back() + 0.01, x1 - noseLen * (1 - i / 6.0)));
        std::sort(xs.begin(), xs.end());
        xs.erase(std::unique(xs.begin(), xs.end(), [](double a, double b) { return std::fabs(a - b) < 0.005; }), xs.end());
        // windscreen rake: the cab roof ends 'rake' behind the cab front at the top
        auto secRaked = [&](double x) {
            HullSec h = sec(x);
            if (!apc && x > cabFront - rake && x <= cabFront + 1e-6) {
                double t = (x - (cabFront - rake)) / std::max(1e-3, rake);   // 0 at roof edge, 1 at the belt
                for (auto& p : h.pts) if (p.second > zBelt) p.second = zBelt + (p.second - zBelt) * (1 - t) + 0.0;
            }
            return h;
        };
        hullPrism(body, xs, secRaked, P, 0.75f, 0.05f);
        frontFaceX = [=](double z) { return apc ? x1 - 1.3 * (1 - std::clamp((z - zs) / std::max(0.2, cabTop - zs), 0.0, 1.0)) * 0.0 + 0.0 : cabFront - rake * std::clamp((z - zBelt) / std::max(0.2, cabTop - zBelt), 0.0, 1.0); };
        sideY = [=](double z) { double t = std::clamp((z - zBelt) / std::max(0.2, cabTop - zBelt), 0.0, 1.0); return yw - t * taper; };
        // fenders over the wheels, bumper, steps, rear door
        for (auto& ax : prof.axles) {
            double R = ax.tyre.radius;
            for (double s : {-1.0, 1.0}) {
                extras.box({ax.x, s * (yl + yw) * 0.5 + s * 0.06, R * 2 + 0.06}, {R * 1.05, (yw - yl) * 0.5 + 0.08, 0.03}, P, 0.8f, 0);
                extras.box({ax.x + R * 1.0, s * (yl + yw) * 0.5 + s * 0.06, R * 1.55}, {0.02, (yw - yl) * 0.5 + 0.08, R * 0.5}, P, 0.8f, 0);
                extras.box({ax.x - R * 1.0, s * (yl + yw) * 0.5 + s * 0.06, R * 1.55}, {0.02, (yw - yl) * 0.5 + 0.08, R * 0.5}, P, 0.8f, 0);
            }
        }
        extras.box({x1 + 0.05, 0, zf + 0.3}, {0.06, W * 0.45, 0.12}, dark, 0.7f, 0.3f);              // bumper / winch guard
        for (double s : {-1.0, 1.0}) extras.box({x1 - 0.03, s * (W * 0.32), zf + 0.75}, {0.03, 0.12, 0.06}, rgb(235, 230, 210, kGlow), 0.2f, 0);   // lamps in guards
        extras.box({x0 - 0.02, 0, (zs + cabTop) * 0.5}, {0.02, 0.45, (cabTop - zs) * 0.38}, rgb(70, 74, 62, kPaint), 0.8f, 0);   // rear door
        extras.box({x0 - 0.12, 0, zs - 0.15}, {0.1, 0.4, 0.03}, steel, 0.8f, 0.4f);                                            // step
        std::string roof = rj.get("roof", apc ? "turret" : "none");
        double roofX = std::min(cabFront - 1.1, x0 + 0.55 * (cabFront - x0) + 0.6);   // roof equipment behind the driver
        if (roof == "turret") {   // generic small turret housing on the roof
            double ts = rj.get("turret_scale", 1.0);
            double tx = apc ? 0.2 : roofX;
            extras.cyl({tx, 0, cabTop}, {tx, 0, cabTop + 0.45 * ts}, 0.75 * ts, 0.6 * ts, hi ? 24 : 10, P, 0.75f, 0.05f, true);
            extras.cyl({tx + 0.5 * ts, 0, cabTop + 0.25 * ts}, {tx + 1.8 * ts, 0, cabTop + 0.25 * ts}, 0.04, 0.035, 10, dark, 0.6f, 0.4f, true);
        } else if (roof == "ring") {   // open roof ring with shield plates (no weapon modelled)
            int sg = hi ? 24 : 10;
            extras.cyl({roofX, 0, cabTop}, {roofX, 0, cabTop + 0.12}, 0.62, 0.62, sg, steel, 0.7f, 0.2f, true);
            extras.box({roofX + 0.5, 0, cabTop + 0.4}, {0.025, 0.42, 0.28}, Mat3::rotY(0.2), P, 0.75f, 0.05f);
            for (double s : {-1.0, 1.0})
                extras.box({roofX + 0.2, s * 0.5, cabTop + 0.36}, {0.25, 0.025, 0.24}, Mat3::rotZ(s * 0.5), P, 0.75f, 0.05f);
        } else if (roof == "enclosed" || roof == "twin") {   // enclosed faceted cupola(s) with vision blocks
            int n = roof == "twin" ? 2 : 1;
            for (int k = 0; k < n; ++k) {
                double cx = n == 1 ? roofX : roofX + (k ? -0.75 : 0.55);
                double r = n == 1 ? 0.62 : 0.45, hgt = n == 1 ? 0.5 : 0.42;
                extras.cyl({cx, 0, cabTop}, {cx, 0, cabTop + hgt}, r, r * 0.85, 8, P, 0.75f, 0.05f, true);
                extras.cyl({cx, 0, cabTop + hgt}, {cx, 0, cabTop + hgt + 0.06}, r * 0.5, r * 0.5, hi ? 16 : 8, P, 0.75f, 0.05f, true);
                for (int i = 0; i < 4; ++i) {
                    double a = kPi * 0.5 * i;
                    Vec3 c{cx + r * 0.9 * std::cos(a), r * 0.9 * std::sin(a), cabTop + hgt * 0.6};
                    glass.box(c, {0.01, 0.12, 0.05}, Mat3::rotZ(a), glassC, 0.05f, 0.2f);
                }
            }
        } else if (roof == "hatch") {   // flat roof hatches
            for (double s : {-1.0, 1.0}) extras.box({roofX, s * 0.42, cabTop + 0.03}, {0.32, 0.3, 0.03}, P, 0.8f, 0);
        }
        // troop-compartment side windows (armoured glass), behind the driver's door
        int sideWin = static_cast<int>(rj.get("side_windows", 0.0));
        if (sideWin > 0 && !apc) {
            double xa = x0 + 0.5, xb = std::min(cabFront - 1.15, eye.x - 0.6);
            double z = zBelt + 0.5 * (cabTop - zBelt), hw = 0.32 * (cabTop - zBelt);
            double pitch = (xb - xa) / sideWin;
            for (int i = 0; i < sideWin && pitch > 0.35; ++i) {
                double xc = xa + pitch * (i + 0.5), w = std::min(0.45, pitch * 0.7);
                double yy = sideY(z) + 0.012;
                for (double s : {-1.0, 1.0}) {
                    Vec3 a{xc - w / 2, s * yy, z - hw}, b{xc + w / 2, s * yy, z - hw}, c{xc + w / 2, s * yy, z + hw}, d{xc - w / 2, s * yy, z + hw};
                    if (s > 0) glass.quad(a, b, c, d, glassC, 0.05f, 0.1f); else glass.quad(b, a, d, c, glassC, 0.05f, 0.1f);
                    extras.box({xc, s * (yy + 0.01), z + hw + 0.025}, {w / 2 + 0.03, 0.015, 0.025}, dark, 0.6f, 0.2f);
                }
            }
        }
        if (rj.get("spare_wheel", 0.0) > 0.5 && !prof.axles.empty()) {   // spare wheel on the rear
            double R = prof.axles[0].tyre.radius, tw = prof.axles[0].tyre.width;
            extras.cyl({x0 - 0.06, -W * 0.22, zs + R * 0.9}, {x0 - 0.06 - tw * 0.8, -W * 0.22, zs + R * 0.9}, R * 0.9, R * 0.9, hi ? 24 : 12, rgb(22, 22, 22), 0.9f, 0, true);
            extras.cyl({x0 - 0.06 - tw * 0.8, -W * 0.22, zs + R * 0.9}, {x0 - 0.08 - tw * 0.8, -W * 0.22, zs + R * 0.9}, R * 0.5, R * 0.5, hi ? 16 : 8, rgb(70, 74, 62), 0.6f, 0.2f, true);
        }
        if (rj.get("grille", 0.0) > 0.5 && cabFront < x1 - 0.3) {   // radiator grille of a commercial-derived bonnet
            double gz = zf + 0.55, gh = std::max(0.15, topAt(x1 - 0.05) - 0.3 - gz);
            extras.box({x1 + 0.005, 0, gz + gh * 0.5}, {0.012, W * 0.28, gh * 0.5}, dark, 0.7f, 0.2f);
            for (int i = -3; i <= 3; ++i) extras.box({x1 + 0.02, i * W * 0.08, gz + gh * 0.5}, {0.01, 0.012, gh * 0.48}, steel, 0.6f, 0.3f);
        }
        // armoured glass and vision blocks
        for (auto& vb : prof.raw["driver"]["vision"].items()) {
            std::string f = vb.get("face", "front");
            double y = vb.get("y", 0.0), z = vb.get("z", 1.8), w = vb.get("w", 0.4), h = vb.get("h", 0.2);
            if (f == "front") {
                double xa = frontFaceX(z - h / 2), xb = frontFaceX(z + h / 2);
                Vec3 a{xa + 0.012, y - w / 2, z - h / 2}, b{xa + 0.012, y + w / 2, z - h / 2}, c{xb + 0.012, y + w / 2, z + h / 2}, d{xb + 0.012, y - w / 2, z + h / 2};
                glass.quad(a, b, c, d, glassC, 0.05f, 0.1f);
                // frame
                extras.box({0.5 * (xa + xb) + 0.02, y, z + h / 2 + 0.03}, {0.03, w / 2 + 0.05, 0.03}, dark, 0.6f, 0.2f);
                extras.box({0.5 * (xa + xb) + 0.02, y, z - h / 2 - 0.03}, {0.03, w / 2 + 0.05, 0.03}, dark, 0.6f, 0.2f);
            } else {
                double s = f == "left" ? 1.0 : -1.0;
                double x = vb.get("x", 0.0);
                double yy = sideY(z) + 0.012;
                Vec3 a{x - w / 2, s * yy, z - h / 2}, b{x + w / 2, s * yy, z - h / 2}, c{x + w / 2, s * yy, z + h / 2}, d{x - w / 2, s * yy, z + h / 2};
                if (s > 0) glass.quad(a, b, c, d, glassC, 0.05f, 0.1f); else glass.quad(b, a, d, c, glassC, 0.05f, 0.1f);
            }
        }
        // wheels: large off-road tyres, steel wheels
        for (const auto& ax : prof.axles) {
            VehicleVisual::WheelSet ws;
            WheelStyle wst; wst.truck = true; wst.steel = true; wst.face = rgb(70, 74, 62);
            MeshData wm; buildWheel(wm, ax.tyre.radius, ax.tyre.width, wst, hi);
            ws.mesh = wm.upload(); ws.dual = false; ws.width = ax.tyre.width;
            vis.axleWheels.push_back(ws);
        }
    } else {
        // ---------------- tracked vehicle (APC, MBT)
        const auto& T = prof.tracks;
        double gauge = prof.axles.empty() ? 2.5 : prof.axles[0].track;
        double yIn = gauge / 2 - T.width / 2 - 0.05;     // lower hull between the tracks
        double yOut = W / 2 - 0.02;
        double zSp = T.returnZ + 0.12;                   // sponson / track guard level
        bool mbt = hull == "mbt";
        double glacisLen = rj.get("glacis_length", mbt ? 2.0 : 1.0);   // sloped front plate
        auto sec = [&](double x) {
            HullSec h;
            double top = topAt(x);
            double g = std::clamp((x - (x1 - glacisLen)) / glacisLen, 0.0, 1.0);   // 0 behind the glacis, 1 at the nose
            double zt = top - (top - (zf + 0.35)) * g;
            double zb = zf + 0.25 * std::max(0.0, g * 2 - 1);
            double zs = std::min(zSp, zt - 0.02);
            h.pts = {{0, zb}, {yIn, zb + 0.06}, {yIn, std::min(zs, zt) - 0.04}, {yOut, zs}, {yOut, std::max(zs + 0.02, zt - 0.12)}, {yOut - 0.12, std::max(zs + 0.03, zt)}, {0, std::max(zs + 0.03, zt)}};
            return h;
        };
        std::vector<double> xs{x0, x0 + 0.08};
        for (int i = 0; i <= 8; ++i) xs.push_back(x1 - glacisLen * (1 - i / 8.0));
        for (auto& sc : prof.sections) for (double b : {sc.xFrom, sc.xTo})   // roof steps between body sections
            if (b > x0 + 0.1 && b < x1 - 0.1) { xs.push_back(b - 0.01); xs.push_back(b + 0.01); }
        std::sort(xs.begin(), xs.end());
        xs.erase(std::unique(xs.begin(), xs.end(), [](double a, double b) { return std::fabs(a - b) < 0.005; }), xs.end());
        hullPrism(body, xs, sec, P, 0.8f, 0.05f);
        hullTop = [=](double x) { return sec(x).pts.back().second; };
        // side skirts over the upper track run
        for (double s : {-1.0, 1.0}) extras.box({0, s * (yOut + 0.01), zSp - 0.16}, {L * 0.47, 0.012, 0.16}, P, 0.85f, 0);
        // driver's hatch and periscope heads
        double roofZ = hullTop(eye.x);
        double hz = roofZ + 0.03;
        extras.cyl({eye.x - 0.05, eye.y, roofZ}, {eye.x - 0.05, eye.y, hz + 0.02}, 0.36, 0.36, hi ? 24 : 10, P, 0.75f, 0.05f, true);   // hatch ring
        for (auto& vb : prof.raw["driver"]["vision"].items()) {
            double y = vb.get("y", 0.0), yaw = ids::deg2rad(vb.get("yaw_deg", 0.0)), w = vb.get("w", 0.2), h = vb.get("h", 0.06);
            double px = eye.x + 0.3;
            double rz = hullTop(px);
            Vec3 c{px, y, rz + 0.06};
            Mat3 R = Mat3::rotZ(yaw);
            extras.box(c, {0.08, w / 2 + 0.02, 0.07}, R, steel, 0.6f, 0.3f);
            Vec3 gc = c + R * Vec3{0.081, 0, 0.01};
            glass.box(gc, {0.002, w / 2, h / 2 + 0.01}, R, glassC, 0.05f, 0.2f);
        }
        std::string turret = rj.get("turret", "round");
        if (mbt && turret == "angular") {
            // generic welded wedge turret (visual only): narrow nose, wide sides, rear bustle
            double tx = -0.3, tz = topAt(tx), th = 0.72;
            auto tsec = [&](double x) {
                double u = x - tx;   // + forward
                double hw = u > 0.4 ? 1.6 - (u - 0.4) * (1.6 - 0.45) / 1.5 : (u > -1.6 ? 1.6 : 1.6 - (-1.6 - u) * 0.6);
                HullSec h; h.pts = {{0, tz}, {hw, tz}, {hw * 0.93, tz + th}, {0, tz + th}};
                return h;
            };
            std::vector<double> txs{tx - 2.5, tx - 1.6, tx - 0.5, tx + 0.4, tx + 1.1, tx + 1.9};
            hullPrism(extras, txs, tsec, P, 0.75f, 0.05f);
            extras.cyl({tx - 0.4, 0.55, tz + th}, {tx - 0.4, 0.55, tz + th + 0.22}, 0.35, 0.3, hi ? 16 : 8, P, 0.75f, 0.05f, true);
            extras.box({tx + 1.95, 0, tz + 0.4}, {0.15, 0.32, 0.22}, P, 0.75f, 0.05f);
            extras.cyl({tx + 2.0, 0, tz + 0.42}, {tx + 6.9, 0, tz + 0.62}, 0.1, 0.08, 14, P, 0.6f, 0.1f, true);
        } else if (mbt && turret == "cast") {
            // generic rounded cast turret with a rear bustle (visual only)
            double tx = -0.2, tz = topAt(tx);
            int sg = hi ? 32 : 12;
            extras.cyl({tx, 0, tz}, {tx, 0, tz + 0.3}, 1.35, 1.32, sg, P, 0.75f, 0.05f, false);
            extras.cyl({tx, 0, tz + 0.3}, {tx, 0, tz + 0.72}, 1.32, 1.0, sg, P, 0.75f, 0.05f, false);
            extras.cyl({tx, 0, tz + 0.72}, {tx, 0, tz + 0.82}, 1.0, 0.6, sg, P, 0.75f, 0.05f, true);
            extras.box({tx - 1.45, 0, tz + 0.4}, {0.4, 0.85, 0.3}, P, 0.75f, 0.05f);
            extras.cyl({tx - 0.3, -0.5, tz + 0.82}, {tx - 0.3, -0.5, tz + 1.05}, 0.38, 0.32, hi ? 16 : 8, P, 0.75f, 0.05f, true);
            extras.box({tx + 1.3, 0, tz + 0.45}, {0.18, 0.38, 0.25}, P, 0.75f, 0.05f);
            extras.cyl({tx + 1.4, 0, tz + 0.48}, {tx + 6.4, 0, tz + 0.66}, 0.1, 0.08, 14, P, 0.6f, 0.1f, true);
            extras.cyl({tx + 3.6, 0, tz + 0.55}, {tx + 4.3, 0, tz + 0.58}, 0.13, 0.13, 14, P, 0.6f, 0.1f, true);
        } else if (mbt) {
            // generic turret and gun (visual only)
            double tx = -0.3, tz = topAt(tx);
            int sg = hi ? 32 : 12;
            extras.cyl({tx, 0, tz}, {tx, 0, tz + 0.35}, 1.45, 1.3, sg, P, 0.75f, 0.05f, false);
            extras.cyl({tx, 0, tz + 0.35}, {tx, 0, tz + 0.62}, 1.3, 0.95, sg, P, 0.75f, 0.05f, false);
            extras.cyl({tx, 0, tz + 0.62}, {tx, 0, tz + 0.72}, 0.95, 0.5, sg, P, 0.75f, 0.05f, true);
            // gun slightly elevated, clear of the driver's head when the hatch is open
            extras.cyl({tx + 1.2, 0, tz + 0.55}, {tx + 6.2, 0, tz + 0.8}, 0.1, 0.08, 14, P, 0.6f, 0.1f, true);
            extras.cyl({tx + 3.2, 0, tz + 0.65}, {tx + 3.9, 0, tz + 0.69}, 0.13, 0.13, 14, P, 0.6f, 0.1f, true);   // fume extractor
        } else {
            // rear door and roof hatches of the troop compartment
            extras.box({x0 - 0.02, 0, (zSp + topAt(x0 + 0.1)) * 0.5}, {0.02, 0.45, (topAt(x0 + 0.1) - zSp) * 0.4}, P, 0.8f, 0);
            extras.box({x0 + 1.2, 0.5, topAt(x0 + 1.2) + 0.02}, {0.45, 0.4, 0.02}, P, 0.8f, 0);
            extras.box({x0 + 1.2, -0.5, topAt(x0 + 1.2) + 0.02}, {0.45, 0.4, 0.02}, P, 0.8f, 0);
            extras.cyl({0.3, -0.4, topAt(0.3)}, {0.3, -0.4, topAt(0.3) + 0.3}, 0.5, 0.45, hi ? 20 : 10, P, 0.75f, 0.05f, true);   // commander's cupola
        }
        for (double s : {-1.0, 1.0}) extras.box({x1 - glacisLen * 0.2, s * (W * 0.38), zf + 0.6}, {0.04, 0.09, 0.06}, rgb(235, 230, 210, kGlow), 0.2f, 0);   // lamps
        // road wheels per station, sprocket and idler, track link
        for (const auto& ax : prof.axles) {
            VehicleVisual::WheelSet ws;
            MeshData wm; roadWheelMesh(wm, ax.tyre.radius, T.width, hi);
            ws.mesh = wm.upload(); ws.width = T.width;
            vis.axleWheels.push_back(ws);
        }
        MeshData sp; sprocketMesh(sp, T.sprocketRadius, T.width, true, hi); vis.sprocket = sp.upload();
        MeshData id; sprocketMesh(id, T.sprocketRadius * 0.95, T.width, false, hi); vis.idler = id.upload();
        double R0 = prof.axles.empty() ? 0.3 : prof.axles[0].tyre.radius;
        int nLinks = std::max(8, static_cast<int>(std::round(2 * kPi * R0 / 0.16)));
        vis.linkPitch = 2 * kPi * R0 / nLinks;
        MeshData lk = trackLinkMesh(vis.linkPitch, T.width); vis.trackLink = lk.upload();
        vis.tracked = true;
        frontFaceX = [=](double) { return eye.x + 0.32; };
    }

    // hatch lid (drawn open or closed)
    if (prof.raw["driver"].has("eye_hatch_up")) {
        MeshData lid;
        lid.cyl({0, 0, 0}, {0, 0, 0.05}, 0.34, 0.34, hi ? 24 : 10, P, 0.75f, 0.05f, true);
        lid.box({0.0, 0.0, 0.07}, {0.12, 0.03, 0.02}, steel, 0.6f, 0.3f);
        vis.hatchLid = lid.upload();
        double roofZ = hullTop(eye.x);
        vis.hatchPos = {eye.x - 0.05, eye.y, roofZ + 0.05};
        vis.hasHatch = true;
    }

    // ---- driver's compartment (closed, openings at the vision blocks only)
    {
        Color wall = rgb(58, 62, 56), floorC = rgb(36, 36, 34);
        double xf = tracked ? eye.x + 0.32 : frontFaceX(eye.z) - 0.05;
        double xb = eye.x - 0.75;
        double yl = std::min(eye.y + 0.55, (tracked ? W / 2 - 0.2 : sideY(eye.z) - 0.05));
        double yr = std::max(eye.y - 0.55, -(tracked ? W / 2 - 0.2 : sideY(eye.z) - 0.05));
        double zr = std::min(eye.z + 0.22, std::min(hullTop(eye.x), hullTop(xf)) - 0.04);
        if (!tracked) zr = std::min(zr, H - 0.06);
        double zfl = std::max(zf + 0.1, eye.z - 1.25);
        std::vector<Hole> front, left, right;
        for (auto& vb : prof.raw["driver"]["vision"].items()) {
            std::string f = vb.get("face", "front");
            double y = vb.get("y", 0.0), z = vb.get("z", eye.z), w = vb.get("w", 0.3), h = vb.get("h", 0.1), x = vb.get("x", 0.0);
            if (tracked) z = eye.z;   // periscope eyepieces at eye level
            if (f == "front") front.push_back({y - w / 2, y + w / 2, z - h / 2, z + h / 2});
            else if (f == "left") left.push_back({x - w / 2, x + w / 2, z - h / 2, z + h / 2});
            else right.push_back({x - w / 2, x + w / 2, z - h / 2, z + h / 2});
        }
        wallWithHoles(inner, yr, yl, zfl, zr, front, [&](double u, double v) { return Vec3{xf, u, v}; }, {-1, 0, 0}, wall, 0.85f);
        wallWithHoles(inner, xb, xf, zfl, zr, left, [&](double u, double v) { return Vec3{u, yl, v}; }, {0, -1, 0}, wall, 0.85f);
        wallWithHoles(inner, xb, xf, zfl, zr, right, [&](double u, double v) { return Vec3{u, yr, v}; }, {0, 1, 0}, wall, 0.85f);
        wallWithHoles(inner, yr, yl, zfl, zr, {}, [&](double u, double v) { return Vec3{xb, u, v}; }, {1, 0, 0}, wall, 0.85f);
        wallWithHoles(inner, xb, xf, yr, yl, {}, [&](double u, double v) { return Vec3{u, v, zr}; }, {0, 0, -1}, wall, 0.85f);
        wallWithHoles(inner, xb, xf, yr, yl, {}, [&](double u, double v) { return Vec3{u, v, zfl}; }, {0, 0, 1}, floorC, 0.95f);
        // frames round the openings
        for (auto& h : front) {
            double cy = 0.5 * (h.u0 + h.u1), cz = 0.5 * (h.v0 + h.v1), hw = 0.5 * (h.u1 - h.u0), hh = 0.5 * (h.v1 - h.v0);
            inner.box({xf - 0.03, cy, cz + hh + 0.02}, {0.03, hw + 0.03, 0.02}, dark, 0.7f, 0);
            inner.box({xf - 0.03, cy, cz - hh - 0.02}, {0.03, hw + 0.03, 0.02}, dark, 0.7f, 0);
            if (tracked) inner.box({xf - 0.08, cy, cz - hh - 0.06}, {0.06, hw + 0.03, 0.03}, rgb(24, 24, 24), 0.9f, 0);   // brow pad
        }
        // instrument panel, steering wheel or tiller yoke, seat
        double dz = eye.z - 0.42;
        inner.box({xf - 0.12, eye.y, dz - 0.05}, {0.1, 0.32, 0.12}, rgb(40, 42, 38), 0.8f, 0);
        vis.steerPos = {std::min(xf - 0.3, eye.x + 0.38), eye.y, eye.z - 0.42};
        vis.steerTilt = (tracked ? 70.0 : 40.0) * kPi / 180.0;
        vis.dialPos[0] = {xf - 0.225, eye.y + 0.12, dz + 0.02}; vis.dialPos[1] = {xf - 0.225, eye.y - 0.12, dz + 0.02};
        inner.box({eye.x - 0.2, eye.y, zfl + 0.35}, {0.25, 0.25, 0.06}, rgb(44, 46, 40), 0.9f, 0);
        inner.box({eye.x - 0.45, eye.y, zfl + 0.7}, {0.06, 0.25, 0.32}, rgb(44, 46, 40), 0.9f, 0);
        addGauges(vis);
    }

    auto addPart = [&](MeshData& m, bool interiorOnly, bool cull) {
        if (!m.count()) return;
        vis.skin.apply(m);
        VehicleVisual::Part p; p.mesh = m.upload(); p.cull = cull; p.interior = interiorOnly;
        vis.parts.push_back(p);
    };
    addPart(body, false, true);
    addPart(extras, false, false);
    addPart(glass, false, true);
    addPart(inner, true, false);
}
